// Books: .txt and .epub from /books. EPUBs are converted to text once and cached.
#include "core.h"
#include "epub.h"

namespace {
// plain ASCII for the built-in fonts
const char* plain(uint32_t c) {
    static char one[2];
    if (c < 128) { one[0] = c; return one; }
    switch (c) {
        case 0x2018: case 0x2019: case 0x201A: case 0x2032: return "'";
        case 0x201C: case 0x201D: case 0x201E: case 0xAB: case 0xBB: return "\"";
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2212: return "-";
        case 0x2014: case 0x2015: return "--";
        case 0x2026: return "...";
        case 0xA0: case 0x2009: case 0x202F: return " ";
        case 0xAD: case 0xFEFF: case 0x200B: return "";
        case 0xDF: return "ss"; case 0xE6: return "ae"; case 0x153: return "oe";
    }
    if (c >= 0xC0 && c <= 0xFF) {                    // Latin-1 letters without their accents
        static const char T[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        one[0] = T[c - 0xC0]; return one;
    }
    return "?";
}

struct Page : App {
    static constexpr int MAXLINES = 13, WIDTH = 228, CHUNK = 1600;
    File f;
    String name, bookId;
    uint32_t size = 0, offset = 0, next = 0;
    bool big = true;
    std::vector<String> lines;
    std::vector<uint32_t> back;
    float slide = 0;
    const char* title() override { return name.c_str(); }
    uint32_t minAwake() override { return 300; }

    // lay out the page starting at byte `from`; returns where the next one starts
    uint32_t layout(uint32_t from, std::vector<String>& out) {
        out.clear();
        gfx.setFont(big ? (const lgfx::IFont*)&fonts::Font2 : &fonts::Font0);
        const int rows = big ? 7 : MAXLINES - 1;
        static uint8_t b[CHUNK];
        if (!f.seek(from)) return from;
        int n = f.read(b, CHUNK);
        String line, word;
        uint32_t wordAt = from;
        int i = 0;
        auto fits = [&](const String& s) { return gfx.textWidth(s) <= WIDTH; };
        auto push = [&]() { out.push_back(line); line = ""; };
        while ((int)out.size() < rows) {
            uint32_t c = 0;
            int len = 1;
            bool end = i >= n;
            if (!end) {
                c = b[i];
                if (c >= 0xC0) {                                  // UTF-8
                    len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
                    if (i + len > n) { if (from + i + len <= size) break; len = n - i; }
                    c &= 0x3F >> (len - 1);
                    for (int k = 1; k < len; k++) c = c << 6 | (b[i + k] & 63);
                }
            }
            if (end || c == ' ' || c == '\n' || c == '\t' || c == '\r') {
                if (word.length()) {
                    String joined = line.length() ? line + " " + word : word;
                    if (fits(joined)) line = joined;
                    else {
                        push();
                        if ((int)out.size() >= rows) return wordAt;          // word starts the next page
                        line = word;
                    }
                    word = "";
                }
                if (end) { if (from + i >= size && line.length()) push(); break; }
                if (c == '\n' && (line.length() || (out.size() && out.back().length()))) push();
                i += len;
                continue;
            }
            if (!word.length()) wordAt = from + i;
            String more = word + plain(c);
            if (!fits(more)) {                                    // a word wider than the screen
                if (line.length()) { push(); if ((int)out.size() >= rows) return wordAt; }
                line = word; push(); word = "";
                continue;
            }
            word = more;
            i += len;
        }
        if (word.length() && (int)out.size() < rows) return wordAt;     // ran out of buffer mid-word
        return from + i;
    }
    bool open(const String& path, const String& title_, const String& id) {
        f = SD.open(path);
        if (!f || !f.size()) { toast("Can't open that book"); return false; }
        name = title_; bookId = id; size = f.size();
        Preferences p; p.begin("books", true);
        offset = p.getUInt(bookId.c_str(), 0);
        big = p.getBool("big", true);
        p.end();
        if (offset >= size) offset = 0;
        back.clear(); slide = 0;
        next = layout(offset, lines);
        return true;
    }
    void remember() {
        if (!bookId.length()) return;
        Preferences p; p.begin("books", false);
        p.putUInt(bookId.c_str(), offset);
        p.putBool("big", big);
        p.end();
    }
    void leave() override { remember(); f.close(); }
    void onSleep() override { remember(); }
    void forward() {
        if (next >= size || next <= offset) { toast("The end"); return; }
        back.push_back(offset);
        if (back.size() > 200) back.erase(back.begin());
        offset = next; next = layout(offset, lines); slide = 1;
    }
    void backward() {
        if (!offset) return;
        uint32_t to = 0;
        if (back.size()) { to = back.back(); back.pop_back(); }
        else {                       // no history (just resumed): page forward from a bit earlier
            uint32_t at = offset > 1200 ? offset - 1200 : 0;
            std::vector<String> tmp;
            for (int guard = 0; guard < 20; guard++) {
                to = at;
                uint32_t n = layout(at, tmp);
                if (n >= offset || n <= at) break;
                at = n;
            }
        }
        offset = to; next = layout(offset, lines); slide = -1;
    }
    void key(const Ev& e) override;
    void update(float dt) override { slide = approach(slide * 100, 0, dt, 18) / 100; }
    void draw(int ox) override {
        gfx.setFont(big ? (const lgfx::IFont*)&fonts::Font2 : &fonts::Font0);
        gfx.setTextColor(C_TEXT);
        int x = ox + 6 + (int)(slide * 60), step = big ? 16 : 9;
        for (int i = 0; i < (int)lines.size(); i++) gfx.drawString(lines[i], x, 18 + i * step);
        gfx.fillRect(ox, SH - 2, size ? (int)((uint64_t)SW * std::min(next, size) / size) : 0, 2, accentColor());
    }
} page;
void Page::key(const Ev& e) {
    if (e.k == K::Back) closeApp();
    else if (e.k == K::Right || e.k == K::Down || e.k == K::Enter || (e.k == K::Char && e.c == ' ')) forward();
    else if (e.k == K::Left || e.k == K::Up || e.k == K::Del) backward();
    else if (e.k == K::Char && e.c == 'f') { big = !big; back.clear(); next = layout(offset, lines); }
}

String hashName(const String& s, uint32_t n) {
    uint32_t h = 2166136261u;
    for (char c : s) h = (h ^ (uint8_t)c) * 16777619u;
    h = (h ^ n) * 16777619u;
    char b[12];
    snprintf(b, sizeof(b), "%08x", (unsigned)h);
    return b;
}

void busy(const char* s) {
    gfx.fillRoundRect(30, 50, SW - 60, 36, 10, C_CARD);
    gfx.setFont(&fonts::Font2); gfx.setTextColor(C_TEXT); gfx.setTextDatum(middle_center);
    gfx.drawString(s, SW / 2, 68);
    gfx.setTextDatum(top_left);
    gfx.pushSprite(0, 0);
}

bool convert(const String& from, const String& to) {
    File in = SD.open(from);
    if (!in) return false;
    SD.mkdir("/books/.cache");
    String tmp = to + ".tmp";
    File out = SD.open(tmp, FILE_WRITE);
    if (!out) return false;
    size_t total = 0;
    int n = epub::convert(
        [&](uint32_t off, void* buf, size_t len) { return in.seek(off) && in.read((uint8_t*)buf, len) == len; }, in.size(),
        [&](const char* p, size_t len) { total += len; return out.write((const uint8_t*)p, len) == len; });
    out.close(); in.close();
    if (!n || !total) { SD.remove(tmp); return false; }
    SD.remove(to);
    return SD.rename(tmp, to);
}

struct Books : App {
    std::vector<String> files;
    ListView list;
    const char* title() override { return "Books"; }
    void enter() override {
        files.clear();
        if (sdReady()) {
            SD.mkdir("/books");
            File d = SD.open("/books");
            for (File f = d.openNextFile(); f && files.size() < 150; f = d.openNextFile()) {
                String n = f.name(); n = n.substring(n.lastIndexOf('/') + 1);
                String low = n; low.toLowerCase();
                if (!f.isDirectory() && !n.startsWith(".") && (low.endsWith(".txt") || low.endsWith(".epub"))) files.push_back(n);
                f.close();
            }
        }
        std::sort(files.begin(), files.end(), [](const String& a, const String& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
        list.setCount(files.size());
    }
    static String stem(const String& n) { return n.substring(0, n.lastIndexOf('.')); }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e) || e.k != K::Enter || files.empty()) return;
        String n = files[list.sel], path = "/books/" + n, low = n;
        low.toLowerCase();
        File f = SD.open(path);
        if (!f) { toast("Can't open that book"); return; }
        String id = hashName(n, f.size());
        f.close();
        if (low.endsWith(".epub")) {
            String cache = "/books/.cache/" + id + ".txt";
            if (!SD.exists(cache)) {
                busy("Preparing book...");
                if (!convert(path, cache)) { toast("Couldn't read that EPUB"); return; }
            }
            path = cache;
        }
        if (page.open(path, stem(n), id)) openApp(&page);
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (files.empty()) {
            gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
            gfx.drawString("Put .epub or .txt files", ox + 10, 50);
            gfx.drawString("in /books on the card", ox + 10, 70);
            return;
        }
        list.draw(ox, [this](int i) { return stem(files[i]); });
    }
} books;
}  // namespace

App* booksApp() { return &books; }
