#include "art.h"

namespace art {
namespace {
struct Pic { uint32_t off = 0, len = 0; };

uint32_t be(const uint8_t* b, int n) { uint32_t v = 0; while (n--) v = v << 8 | *b++; return v; }
uint32_t syncsafe(const uint8_t* b) { return (b[0] & 127) << 21 | (b[1] & 127) << 14 | (b[2] & 127) << 7 | (b[3] & 127); }

// ID3v2.3 / 2.4 "APIC" frame
bool fromId3(File& f, Pic& pic) {
    uint8_t h[10];
    if (!f.seek(0) || f.read(h, 10) != 10 || memcmp(h, "ID3", 3) || h[3] < 3 || h[3] > 4 || (h[5] & 0x80)) return false;
    uint32_t end = std::min<uint32_t>(10 + syncsafe(h + 6), f.size()), at = 10;
    if (h[5] & 0x40) {                               // extended header
        uint8_t e[4];
        if (f.read(e, 4) != 4) return false;
        at += h[3] == 4 ? syncsafe(e) : be(e, 4) + 4;
    }
    while (at + 10 <= end) {
        uint8_t fh[10];
        if (!f.seek(at) || f.read(fh, 10) != 10 || !fh[0]) return false;
        uint32_t size = h[3] == 4 ? syncsafe(fh + 4) : be(fh + 4, 4);
        if (!size || size > end - at - 10) return false;
        if (!memcmp(fh, "APIC", 4) && !fh[9]) {      // not compressed / encrypted
            int enc = f.read();
            int c;
            while ((c = f.read()) > 0) {}             // mime type
            f.read();                                 // picture type
            if (enc == 1 || enc == 2) { int a, b; do { a = f.read(); b = f.read(); } while (a >= 0 && b >= 0 && (a || b)); }
            else while ((c = f.read()) > 0) {}
            uint32_t data = f.position();
            if (data >= at + 10 + size) return false;
            pic.off = data;
            pic.len = at + 10 + size - data;
            return true;
        }
        at += 10 + size;
    }
    return false;
}
// FLAC PICTURE metadata block
bool fromFlac(File& f, Pic& pic) {
    uint8_t h[8];
    if (!f.seek(0) || f.read(h, 4) != 4 || memcmp(h, "fLaC", 4)) return false;
    uint32_t at = 4;
    for (int guard = 0; guard < 64; guard++) {
        if (!f.seek(at) || f.read(h, 4) != 4) return false;
        uint32_t size = be(h + 1, 3);
        if ((h[0] & 127) == 6) {
            if (f.read(h, 8) != 8) return false;      // picture type, mime length
            uint32_t mime = be(h + 4, 4);
            if (mime > size || !f.seek(f.position() + mime) || f.read(h, 4) != 4) return false;
            uint32_t desc = be(h, 4);
            if (desc > size || !f.seek(f.position() + desc + 16) || f.read(h, 4) != 4) return false;
            pic.off = f.position();
            pic.len = be(h, 4);
            return pic.len && pic.len <= size && pic.off + pic.len <= f.size();
        }
        if (h[0] & 128) return false;                 // last block
        at += 4 + size;
    }
    return false;
}
// lets the image decoder stream a slice of a file without loading it into RAM
struct Slice : public lgfx::DataWrapper {
    File* f;
    uint32_t start, len, pos = 0;
    Slice(File* file, Pic p) : f(file), start(p.off), len(p.len) { f->seek(start); }
    int read(uint8_t* buf, uint32_t n) override {
        n = std::min(n, len - pos);
        int got = n ? f->read(buf, n) : 0;
        if (got > 0) pos += got;
        return got;
    }
    void skip(int32_t n) override { seek(pos + n); }
    bool seek(uint32_t p) override { pos = std::min(p, len); return f->seek(start + pos); }
    void close() override {}
    int32_t tell() override { return pos; }
};
bool draw(File& f, Pic p, M5Canvas& out) {
    uint8_t m[4];
    if (p.len < 8 || !f.seek(p.off) || f.read(m, 4) != 4) return false;
    Slice s(&f, p);
    out.fillScreen(0);
    if (m[0] == 0xFF && m[1] == 0xD8)
        return out.drawJpg(&s, 0, 0, SIZE, SIZE, 0, 0, 0.0f, 0.0f, middle_center);
    if (!memcmp(m, "\x89PNG", 4))
        return out.drawPng(&s, 0, 0, SIZE, SIZE, 0, 0, 0.0f, 0.0f, middle_center);
    return false;
}
}  // namespace

static bool find(fs::FS& fs, const String& track, M5Canvas& out);
bool load(fs::FS& fs, const String& track, M5Canvas& out) {
    bool ok = find(fs, track, out);
    out.releasePngMemory();          // the PNG decoder otherwise keeps tens of KB
    return ok;
}
static bool find(fs::FS& fs, const String& track, M5Canvas& out) {
    String lower = track;
    lower.toLowerCase();
    File f = fs.open(track, FILE_READ);
    if (f) {
        Pic p;
        bool ok = ((lower.endsWith(".mp3") && fromId3(f, p)) || (lower.endsWith(".flac") && fromFlac(f, p))) && draw(f, p, out);
        f.close();
        if (ok) return true;
    }
    String dir = track.substring(0, track.lastIndexOf('/') + 1);
    for (const char* name : {"cover.jpg", "folder.jpg", "front.jpg", "cover.png"}) {
        if (!fs.exists(dir + name)) continue;
        File img = fs.open(dir + name, FILE_READ);
        if (!img) continue;
        bool ok = draw(img, {0, (uint32_t)img.size()}, out);
        img.close();
        if (ok) return true;
    }
    return false;
}
}  // namespace art
