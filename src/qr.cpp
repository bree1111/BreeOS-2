// Show a QR code for a phone to scan: Wi-Fi, a contact, or any text
#include "core.h"
#include "extras.h"

namespace {
String data, label;

struct Code : App {
    const char* title() override { return "QR code"; }
    bool fullScreen() override { return true; }
    uint32_t minAwake() override { return 120; }
    void enter() override { M5Cardputer.Display.setBrightness(std::max<int>(cfg.brightness, 150)); }   // cameras need light
    void leave() override { M5Cardputer.Display.setBrightness(cfg.brightness); }
    void onSleep() override {}
    void key(const Ev& e) override { if (e.k == K::Back || e.k == K::Enter) closeApp(); }
    void draw(int ox) override {
        gfx.fillRect(ox, 0, SW, SH, C_BG);
        gfx.qrcode(data.c_str(), ox, 0, SH, 1, true);
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_TEXT);
        gfx.drawString(fitText(label, SW - SH - 8), ox + SH + 6, 50);
        gfx.setTextColor(C_DIM);
        gfx.drawString("scan me", ox + SH + 6, 70);
    }
} code;

void show(const String& d, const String& l) { data = d; label = l; openApp(&code); }

String escape(const String& s) {                 // the Wi-Fi code format reserves these
    String o;
    for (char c : s) { if (strchr("\\;,:\"", c)) o += '\\'; o += c; }
    return o;
}
void saveText(const String& text) {              // runs while the editor is still open
    data = text; label = "Text";
}

struct Pick : App {                              // choose a contact
    std::vector<String> lines;
    ListView list;
    const char* title() override { return "Share contact"; }
    void enter() override {
        lines.clear();
        String all = readFile("/bree/contacts.txt");
        for (int a = 0; a < (int)all.length();) {
            int b = all.indexOf('\n', a);
            if (b < 0) b = all.length();
            if (b > a) lines.push_back(all.substring(a, b));
            a = b + 1;
        }
        list.sel = 0; list.setCount(lines.size());
    }
    void leave() override { lines.clear(); }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e) || e.k != K::Enter || lines.empty()) return;
        String f[4], line = lines[list.sel];
        for (int i = 0, a = 0; i < 4 && a <= (int)line.length(); i++) {
            int b = line.indexOf('|', a);
            if (b < 0) b = line.length();
            f[i] = line.substring(a, b);
            a = b + 1;
        }
        String v = "BEGIN:VCARD\nVERSION:3.0\nFN:" + f[0] + "\n";
        if (f[1].length()) v += "TEL:" + f[1] + "\n";
        if (f[2].length()) v += "EMAIL:" + f[2] + "\n";
        show(v + "END:VCARD", f[0]);
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (lines.empty()) { gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM); gfx.drawString("No contacts yet", ox + 10, 60); return; }
        list.draw(ox, [this](int i) { return lines[i].substring(0, lines[i].indexOf('|')); });
    }
} pick;

struct Menu : App {
    ListView list;
    const char* title() override { return "QR code"; }
    void enter() override { list.setCount(3); data = ""; }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e) || e.k != K::Enter) return;
        if (list.sel == 0) {
            String s = net::ssid(), p = net::pass();
            if (!s.length()) { toast("Set Wi-Fi in Settings"); return; }
            show(String("WIFI:T:") + (p.length() ? "WPA" : "nopass") + ";S:" + escape(s) + ";P:" + escape(p) + ";;", s);
        } else if (list.sel == 1) openApp(&pick);
        else { data = ""; editText("Text or link", "", saveText, 200); waiting = true; }
    }
    bool waiting = false;
    void update(float dt) override {
        list.update(dt);
        if (waiting) {                            // the editor has closed
            waiting = false;
            if (data.length()) { label = "Text"; openApp(&code); }
        }
    }
    void draw(int ox) override {
        list.draw(ox, [](int i) { return String(i == 0 ? "Wi-Fi network" : i == 1 ? "Share a contact" : "Text or link"); });
    }
} menu;
}  // namespace

App* qrApp() { return &menu; }
