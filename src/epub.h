// EPUB (a zip of XHTML chapters) -> one plain UTF-8 text file. No hardware dependencies.
#pragma once
#include <Arduino.h>
#include <functional>
#include <vector>
#include <miniz.h>

namespace epub {
using Reader = std::function<bool(uint32_t off, void* buf, size_t n)>;
using Sink = std::function<bool(const char* p, size_t n)>;      // false = stop

inline uint32_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

struct Zip {
    Reader read;
    uint32_t size = 0, dir = 0, count = 0;
    bool open(Reader r, uint32_t n) {
        read = r; size = n;
        if (n < 22) return false;
        uint32_t look = std::min<uint32_t>(n, 2048);
        std::vector<uint8_t> t(look);
        if (!read(n - look, t.data(), look)) return false;
        for (int i = (int)look - 22; i >= 0; i--)
            if (le32(&t[i]) == 0x06054b50) { count = le16(&t[i + 10]); dir = le32(&t[i + 16]); return dir < n; }
        return false;
    }
    // stream one file out of the archive
    bool extract(const String& name, Sink sink) {
        uint32_t at = dir;
        for (uint32_t i = 0; i < count; i++) {
            uint8_t h[46];
            if (!read(at, h, 46) || le32(h) != 0x02014b50) return false;
            uint32_t nl = le16(h + 28);
            if (nl == name.length()) {
                std::vector<char> s(nl + 1, 0);
                if (!read(at + 46, s.data(), nl)) return false;
                if (name == s.data()) return data(le32(h + 42), le32(h + 20), le16(h + 10), sink);
            }
            at += 46 + nl + le16(h + 30) + le16(h + 32);
        }
        return false;
    }
    bool data(uint32_t local, uint32_t csize, int method, Sink& sink) {
        uint8_t h[30];
        if (!read(local, h, 30) || le32(h) != 0x04034b50) return false;
        uint32_t at = local + 30 + le16(h + 26) + le16(h + 28), left = csize;
        std::vector<uint8_t> in(1024);
        if (method == 0) {
            while (left) {
                uint32_t n = std::min<uint32_t>(left, in.size());
                if (!read(at, in.data(), n) || !sink((const char*)in.data(), n)) return false;
                at += n; left -= n;
            }
            return true;
        }
        if (method != 8) return false;
        uint8_t* dict = (uint8_t*)malloc(TINFL_LZ_DICT_SIZE);
        tinfl_decompressor* d = (tinfl_decompressor*)malloc(sizeof(tinfl_decompressor));
        bool ok = dict && d;
        if (ok) tinfl_init(d);
        size_t have = 0, used = 0, out = 0;
        while (ok) {
            if (used == have && left) {
                have = std::min<uint32_t>(left, in.size()); used = 0;
                ok = read(at, in.data(), have);
                if (!ok) break;
                at += have; left -= have;
            }
            size_t inN = have - used, outN = TINFL_LZ_DICT_SIZE - out;
            tinfl_status st = tinfl_decompress(d, in.data() + used, &inN, dict, dict + out, &outN, left ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            used += inN;
            if (outN && !sink((const char*)dict + out, outN)) { ok = false; break; }
            out = (out + outN) & (TINFL_LZ_DICT_SIZE - 1);
            if (st == TINFL_STATUS_DONE) break;
            if (st < 0 || (!inN && !outN && !left)) ok = false;
        }
        free(d); free(dict);
        return ok;
    }
    bool text(const String& name, String& s, size_t max = 96000) {
        s = "";
        return extract(name, [&](const char* p, size_t n) { return s.length() + n <= max && s.concat(p, n); });
    }
};

// value of attribute `a` inside one tag
inline String attr(const String& tag, const char* a) {
    int n = strlen(a);
    for (int i = tag.indexOf(a); i >= 0; i = tag.indexOf(a, i + 1)) {
        if (i == 0 || !isspace((uint8_t)tag[i - 1])) continue;
        int p = i + n;
        while (p < (int)tag.length() && isspace((uint8_t)tag[p])) p++;
        if (tag[p] != '=') continue;
        do p++; while (p < (int)tag.length() && isspace((uint8_t)tag[p]));
        char q = tag[p];
        if (q != '"' && q != '\'') continue;
        int e = tag.indexOf(q, p + 1);
        return e < 0 ? String() : tag.substring(p + 1, e);
    }
    return "";
}
// next <name ...> or <ns:name ...> at or after `from`
inline bool nextTag(const String& x, const char* name, int& from, String& tag) {
    for (int i = x.indexOf('<', from); i >= 0; i = x.indexOf('<', i + 1)) {
        int e = x.indexOf('>', i);
        if (e < 0) break;
        int p = i + 1;
        while (p < e && !isspace((uint8_t)x[p]) && x[p] != '/') p++;
        String n = x.substring(i + 1, p);
        n = n.substring(n.indexOf(':') + 1);
        if (n == name) { tag = x.substring(i, e + 1); from = e + 1; return true; }
    }
    return false;
}
inline String resolve(const String& base, String href) {
    int hash = href.indexOf('#');
    if (hash >= 0) href.remove(hash);
    String dec;
    for (int i = 0; i < (int)href.length(); i++) {
        if (href[i] == '%' && i + 2 < (int)href.length()) { char h[3] = {href[i + 1], href[i + 2], 0}; dec += (char)strtol(h, nullptr, 16); i += 2; }
        else dec += href[i];
    }
    String dir = base.substring(0, base.lastIndexOf('/') + 1);
    while (dec.startsWith("../")) {
        dec.remove(0, 3);
        dir.remove(dir.length() ? dir.length() - 1 : 0);
        dir = dir.substring(0, dir.lastIndexOf('/') + 1);
    }
    return dir + dec;
}

// Streaming tag stripper: feed XHTML in any size pieces, text comes out of the sink
struct Strip {
    Sink out;
    String tag, ent, buf;
    bool inTag = false, comment = false, inEnt = false, space = false, ok = true;
    int skip = 0, breaks = 2;
    explicit Strip(Sink s) : out(s) {}
    void flush() { if (buf.length()) { ok = ok && out(buf.c_str(), buf.length()); buf = ""; } }
    void put(const char* s) {
        if (skip) return;
        if (space && !breaks) buf += ' ';
        space = false; breaks = 0;
        buf += s;
        if (buf.length() > 512) flush();
    }
    void newline(int n) {
        space = false;
        while (breaks < n) { buf += '\n'; breaks++; }
    }
    void point(uint32_t c) {
        char u[5] = {0};
        if (c < 0x80) u[0] = c;
        else if (c < 0x800) { u[0] = 0xC0 | c >> 6; u[1] = 0x80 | (c & 63); }
        else if (c < 0x10000) { u[0] = 0xE0 | c >> 12; u[1] = 0x80 | ((c >> 6) & 63); u[2] = 0x80 | (c & 63); }
        else { u[0] = '?'; }
        if (c == 160 || c == 32) space = true; else put(u);
    }
    void entity() {
        static const struct { const char* n; uint32_t c; } T[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
            {"nbsp", 160}, {"mdash", 0x2014}, {"ndash", 0x2013}, {"hellip", 0x2026}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C}, {"rdquo", 0x201D}};
        if (ent.startsWith("#")) { point(ent[1] == 'x' || ent[1] == 'X' ? strtoul(ent.c_str() + 2, nullptr, 16) : strtoul(ent.c_str() + 1, nullptr, 10)); return; }
        for (auto& e : T) if (ent == e.n) { point(e.c); return; }
        point('?');
    }
    void endTag() {
        bool closing = tag.startsWith("/"), selfClosed = tag.endsWith("/");
        int p = closing ? 1 : 0, e = p;
        while (e < (int)tag.length() && !isspace((uint8_t)tag[e]) && tag[e] != '/') e++;
        String n = tag.substring(p, e); n.toLowerCase();
        if (n == "head" || n == "style" || n == "script") { if (closing) { if (skip) skip--; } else if (!selfClosed) skip++; }
        if (skip) return;
        if (n == "br") newline(breaks ? 2 : 1);
        else if (n == "p" || n == "div" || n == "li" || n == "tr" || n == "blockquote" || (n.length() == 2 && n[0] == 'h' && isdigit((uint8_t)n[1]))) newline(n == "p" || n[0] == 'h' ? 2 : 1);
    }
    void feed(const char* p, size_t len) {
        for (size_t i = 0; i < len; i++) {
            char c = p[i];
            if (comment) {                       // tag holds the last two characters
                if (c == '>' && tag == "--") { comment = false; tag = ""; }
                else { tag += c; if (tag.length() > 2) tag.remove(0, 1); }
            } else if (inTag) {
                if (c == '>') { inTag = false; endTag(); }
                else {
                    if (tag.length() < 60) tag += c; else if (c == '/') tag += c; else if (tag.endsWith("/")) tag.remove(tag.length() - 1);
                    if (tag == "!--") { comment = true; inTag = false; tag = ""; }
                }
            } else if (c == '<') { inTag = true; tag = ""; inEnt = false; }
            else if (inEnt) {
                if (c == ';') { inEnt = false; entity(); }
                else if (ent.length() < 10 && (isalnum((uint8_t)c) || c == '#')) ent += c;
                else { inEnt = false; put("&"); put(ent.c_str()); i--; }
            } else if (c == '&') { inEnt = true; ent = ""; }
            else if (isspace((uint8_t)c)) space = true;
            else { char s[2] = {c, 0}; put(s); }
        }
    }
};

// returns the number of chapters written, 0 on failure
inline int convert(Reader read, uint32_t size, Sink out) {
    Zip z;
    String s, tag, opfPath;
    if (!z.open(read, size) || !z.text("META-INF/container.xml", s)) return 0;
    int at = 0;
    if (!nextTag(s, "rootfile", at, tag) || !(opfPath = attr(tag, "full-path")).length()) return 0;
    String opf;
    if (!z.text(opfPath, opf)) return 0;
    int chapters = 0, spine = 0;
    String ref;
    Strip strip(out);
    while (strip.ok && nextTag(opf, "itemref", spine, ref)) {
        String id = attr(ref, "idref"), item;
        for (int m = 0; nextTag(opf, "item", m, item);) {
            if (attr(item, "id") != id) continue;
            strip.skip = 0; strip.inTag = strip.comment = strip.inEnt = false;
            if (z.extract(resolve(opfPath, attr(item, "href")), [&](const char* p, size_t n) { strip.feed(p, n); return strip.ok; })) chapters++;
            strip.newline(2);
            strip.flush();
            break;
        }
    }
    return strip.ok ? chapters : 0;
}
}  // namespace epub
