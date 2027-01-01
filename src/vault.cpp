#include "vault.h"
#include <Preferences.h>
#include <vector>
#include <algorithm>
#include <mbedtls/pkcs5.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>

namespace {
constexpr int ITERATIONS = 20000;
constexpr size_t MAXFILE = 32000, HEAD = 4 + 12 + 16;
const uint8_t MAGIC[4] = {'B', 'E', 'N', 1};
// stored as one blob so a power cut can't leave half an update
struct Record { uint8_t salt[16], verifier[32], iv[12], tag[16], wrapped[32]; };
Record rec;
bool haveRec = false, haveOld = false, haveKey = false;
uint8_t dataKey[32];
std::vector<String> blocked;        // files we failed to read: never overwrite them
const char* problem = "";

bool pbkdf(const String& pw, const uint8_t* salt, uint8_t* out) {
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const uint8_t*)pw.c_str(), pw.length(),
                                         salt, 16, ITERATIONS, 32, out) == 0;
}
bool subkey(const uint8_t* master, const char* label, uint8_t* out) {
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), master, 32,
                           (const uint8_t*)label, strlen(label), out) == 0;
}
bool same(const uint8_t* a, const uint8_t* b) {
    uint8_t d = 0;
    for (int i = 0; i < 32; i++) d |= a[i] ^ b[i];
    return d == 0;
}
bool gcm(bool enc, const uint8_t* key, const uint8_t* iv, const uint8_t* in, uint8_t* out, size_t n, uint8_t* tag) {
    mbedtls_gcm_context c;
    mbedtls_gcm_init(&c);
    bool ok = mbedtls_gcm_setkey(&c, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
    if (ok && enc) ok = mbedtls_gcm_crypt_and_tag(&c, MBEDTLS_GCM_ENCRYPT, n, iv, 12, nullptr, 0, in, out, 16, tag) == 0;
    else if (ok) ok = mbedtls_gcm_auth_decrypt(&c, n, iv, 12, nullptr, 0, tag, 16, in, out) == 0;
    mbedtls_gcm_free(&c);
    return ok;
}
bool isBlocked(const String& p) {
    for (auto& b : blocked) if (b == p) return true;
    return false;
}
bool load(fs::FS& fs, const String& path, std::vector<uint8_t>& raw) {
    File f = fs.open(path, FILE_READ);
    if (!f || f.size() > MAXFILE + HEAD) return false;
    raw.resize(f.size());
    bool ok = !raw.size() || f.read(raw.data(), raw.size()) == raw.size();
    f.close();
    return ok;
}
bool sealed(const std::vector<uint8_t>& raw) { return raw.size() >= HEAD && !memcmp(raw.data(), MAGIC, 4); }
std::vector<String> privateFiles(fs::FS& fs) {
    std::vector<String> files = {"/bree/todo.txt", "/bree/contacts.txt", "/bree/events.txt", "/bree/passwords.txt"};
    File d = fs.open("/bree/notes");
    if (d) for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        String n = f.name();
        n = n.substring(n.lastIndexOf('/') + 1);
        if (n.endsWith(".tmp")) n.remove(n.length() - 4);
        if (n.endsWith(".txt")) files.push_back("/bree/notes/" + n);
        f.close();
    }
    return files;
}
}  // namespace

namespace vault {
void begin() {
    Preferences p;
    p.begin("lock", true);
    haveRec = p.getBytesLength("v2") == sizeof(rec) && p.getBytes("v2", &rec, sizeof(rec)) == sizeof(rec);
    haveOld = !haveRec && p.getBytesLength("hash") == 32;
    p.end();
    haveKey = false;
    blocked.clear();
}
bool hasPassword() { return haveRec || haveOld; }
bool unlocked() { return haveKey; }
void lock() { mbedtls_platform_zeroize(dataKey, 32); haveKey = false; }

bool setPassword(const String& pw) {
    if (hasPassword() && !haveKey && !haveOld) return false;
    uint8_t key[32], master[32], kek[32];
    if (haveKey) memcpy(key, dataKey, 32); else esp_fill_random(key, 32);
    Record r;
    esp_fill_random(r.salt, 16);
    esp_fill_random(r.iv, 12);
    bool ok = pbkdf(pw, r.salt, master) && subkey(master, "verify", r.verifier) && subkey(master, "wrap", kek) &&
              gcm(true, kek, r.iv, key, r.wrapped, 32, r.tag);
    if (ok) {
        Preferences p;
        p.begin("lock", false);
        ok = p.putBytes("v2", &r, sizeof(r)) == sizeof(r);
        if (ok) { p.remove("hash"); p.remove("salt"); }
        p.end();
    }
    if (ok) { rec = r; haveRec = true; haveOld = false; memcpy(dataKey, key, 32); haveKey = true; }
    return ok;
}
bool check(const String& pw) {
    uint8_t master[32], v[32], kek[32], key[32];
    if (haveOld) {                       // password set by the previous version: upgrade it
        uint8_t salt[16], hash[32];
        Preferences p;
        p.begin("lock", true);
        bool got = p.getBytes("salt", salt, 16) == 16 && p.getBytes("hash", hash, 32) == 32;
        p.end();
        if (!got || !pbkdf(pw, salt, master) || !same(master, hash)) return false;
        setPassword(pw);
        return true;
    }
    if (!haveRec || !pbkdf(pw, rec.salt, master) || !subkey(master, "verify", v) || !same(v, rec.verifier)) return false;
    if (!subkey(master, "wrap", kek) || !gcm(false, kek, rec.iv, rec.wrapped, key, 32, rec.tag)) return false;
    memcpy(dataKey, key, 32);
    haveKey = true;
    return true;
}
void clear() {
    Preferences p;
    p.begin("lock", false);
    p.remove("v2"); p.remove("hash"); p.remove("salt");
    p.end();
    lock();
    haveRec = haveOld = false;
}
bool read(fs::FS& fs, const String& path, String& out) {
    out = "";
    String p = fs.exists(path) ? path : path + ".tmp";      // recover an interrupted save
    if (!fs.exists(p)) return true;                          // nothing there yet
    std::vector<uint8_t> raw;
    bool ok = load(fs, p, raw);
    if (ok && sealed(raw)) {
        size_t n = raw.size() - HEAD;
        std::vector<uint8_t> plain(n + 1, 0);
        ok = haveKey && gcm(false, dataKey, raw.data() + 4, raw.data() + HEAD, plain.data(), n, raw.data() + 16);
        if (ok) out = (const char*)plain.data();
    } else if (ok) {
        raw.push_back(0);
        out = (const char*)raw.data();
    }
    if (!ok) {
        File f = fs.open(p, FILE_READ);
        size_t size = f ? f.size() : 0;
        if (f) f.close();
        problem = size > MAXFILE + HEAD ? "too big" : raw.size() != size || !size ? "card read error"
                  : !haveKey ? "needs password" : "old password key";
    }
    if (!ok && !isBlocked(path)) blocked.push_back(path);
    return ok;
}
const char* why() { return problem; }
bool write(fs::FS& fs, const String& path, const String& data, bool encrypt) {
    if (isBlocked(path) || data.length() > MAXFILE) return false;
    bool seal = encrypt && hasPassword();
    if (seal && !haveKey) return false;                      // never fall back to plain text
    std::vector<uint8_t> raw;
    if (seal) {
        raw.resize(HEAD + data.length());
        memcpy(raw.data(), MAGIC, 4);
        esp_fill_random(raw.data() + 4, 12);
        if (!gcm(true, dataKey, raw.data() + 4, (const uint8_t*)data.c_str(), raw.data() + HEAD, data.length(), raw.data() + 16)) return false;
    } else raw.assign(data.c_str(), data.c_str() + data.length());
    String tmp = path + ".tmp";
    File f = fs.open(tmp, FILE_WRITE);
    bool ok = f && (!raw.size() || f.write(raw.data(), raw.size()) == raw.size());
    if (f) f.close();
    if (ok) { fs.remove(path); ok = fs.rename(tmp, path); }
    return ok;
}
bool sweep(fs::FS& fs, bool encrypt) {
    File root = fs.open("/bree");
    if (!root) return false;                 // card gone: removing the password now would strand files
    root.close();
    std::vector<String> files = privateFiles(fs);
    bool all = true;
    for (auto& path : files) {
        String tmp = path + ".tmp";
        if (!fs.exists(path) && !fs.exists(tmp)) continue;
        std::vector<uint8_t> raw;
        String p = fs.exists(path) ? path : tmp;
        bool ok = load(fs, p, raw);
        if (ok && sealed(raw) == encrypt && p == path) { fs.remove(tmp); continue; }   // already right
        String text;
        ok = read(fs, path, text) && write(fs, path, text, encrypt);
        if (ok) fs.remove(tmp);
        all = all && ok;
    }
    return all;
}
// Rename files the current key can't open to *.locked; nothing is deleted
int setAside(fs::FS& fs) {
    if (hasPassword() && !haveKey) return 0;
    int moved = 0;
    for (auto& path : privateFiles(fs)) {
        bool any = false;
        const String both[] = {path, path + ".tmp"};
        for (const String& p : both) {
            std::vector<uint8_t> raw;
            if (!fs.exists(p) || !load(fs, p, raw) || !sealed(raw)) continue;   // unreadable card: leave it
            std::vector<uint8_t> plain(raw.size() - HEAD + 1);
            if (haveKey && gcm(false, dataKey, raw.data() + 4, raw.data() + HEAD, plain.data(), raw.size() - HEAD, raw.data() + 16)) continue;
            String to = p + ".locked";
            for (int n = 2; fs.exists(to) && n < 100; n++) to = p + ".locked" + n;
            if (fs.rename(p, to)) any = true;
        }
        if (any) {
            moved++;
            blocked.erase(std::remove(blocked.begin(), blocked.end(), path), blocked.end());
        }
    }
    return moved;
}
}  // namespace vault
