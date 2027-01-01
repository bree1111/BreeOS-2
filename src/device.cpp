// Settings sub-screens: Wi-Fi picker and device reset
#include "core.h"
#include "audio.h"
#include "extras.h"
#include "vault.h"
#include <WiFi.h>
#include <nvs_flash.h>

namespace {
// ---------------- Wi-Fi picker ----------------
struct Net { String name; int rssi; bool open; };
String chosen, typedPass;
bool gotPass = false;
void savePass(const String& s) { typedPass = s; gotPass = true; }
void saveHidden(const String& s) { chosen = s; chosen.trim(); }

struct Wifi : App {
    enum State { SCAN, LIST, ASK, HIDDEN, CONNECT } state = SCAN;
    std::vector<Net> nets;
    ListView list;
    uint32_t started = 0;
    const char* title() override { return "Wi-Fi"; }
    uint32_t minAwake() override { return 120; }
    void scan() {
        nets.clear(); list.sel = 0; list.setCount(0);
        WiFi.mode(WIFI_STA);
        WiFi.disconnect();
        WiFi.scanDelete();
        WiFi.scanNetworks(true);                  // in the background, so the spinner moves
        state = SCAN; started = millis();
    }
    void radioOff() { WiFi.scanDelete(); WiFi.disconnect(true); WiFi.mode(WIFI_OFF); }
    void enter() override { net::stopSync(); gotPass = false; scan(); }
    void leave() override { radioOff(); typedPass = ""; }
    void onSleep() override { radioOff(); state = LIST; }
    void connect() {
        gotPass = false;
        WiFi.mode(WIFI_STA);
        WiFi.begin(chosen.c_str(), typedPass.c_str());
        state = CONNECT; started = millis();
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (state != LIST) return;
        if (list.key(e)) return;
        if (e.k == K::Char && e.c == 'r') { scan(); return; }
        if (e.k != K::Enter) return;
        typedPass = "";
        if (list.sel >= (int)nets.size()) { chosen = ""; state = HIDDEN; editText("Network name", "", saveHidden, 32); }
        else {
            chosen = nets[list.sel].name;
            if (nets[list.sel].open) connect();
            else { state = ASK; editText("Wi-Fi password", "", savePass, 63); }
        }
    }
    // update() only runs while this screen is on top, so ASK/HIDDEN here means the editor closed
    void update(float dt) override {
        list.update(dt);
        if (state == SCAN) {
            int n = WiFi.scanComplete();
            if (n == WIFI_SCAN_RUNNING && millis() - started < 15000) return;
            for (int i = 0; i < n; i++) {
                String s = WiFi.SSID(i);
                if (!s.length()) continue;
                bool seen = false;
                for (auto& x : nets) if (x.name == s) { seen = true; x.rssi = std::max<int>(x.rssi, WiFi.RSSI(i)); }
                if (!seen && nets.size() < 30) nets.push_back({s, (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
            }
            std::sort(nets.begin(), nets.end(), [](const Net& a, const Net& b) { return a.rssi > b.rssi; });
            WiFi.scanDelete();
            list.setCount(nets.size() + 1);
            state = LIST;
        } else if (state == HIDDEN) {
            if (chosen.length()) { state = ASK; editText("Wi-Fi password", "", savePass, 63); }
            else state = LIST;
        } else if (state == ASK) {
            if (gotPass) connect(); else state = LIST;      // nothing typed = cancelled
        } else if (state == CONNECT) {
            if (WiFi.status() == WL_CONNECTED) {
                net::setSsid(chosen); net::setPass(typedPass);
                toast("Connected and saved");
                radioOff();
                closeApp();
                net::requestSync(true);
            } else if (millis() - started > 15000) {
                toast("Couldn't connect. Check password");
                scan();
            }
        }
    }
    void spinner(int ox, const String& what) {
        int a = millis() / 3 % 360;
        gfx.fillArc(ox + SW / 2, 58, 18, 14, a, a + 100, accentColor());
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_TEXT); gfx.setTextDatum(top_center);
        gfx.drawString(fitText(what, SW - 20), ox + SW / 2, 90);
        gfx.setTextDatum(top_left);
    }
    void draw(int ox) override {
        if (state == SCAN) { spinner(ox, "Looking for networks"); return; }
        if (state == CONNECT) { spinner(ox, "Connecting to " + chosen); return; }
        list.draw(ox, [this](int i) { return i < (int)nets.size() ? nets[i].name : String("Other network..."); },
                  [this](int i, int x, int y) {
            if (i >= (int)nets.size()) return 0;
            uint16_t c = i == list.sel ? C_BG : C_TEXT;
            int bars = nets[i].rssi > -55 ? 4 : nets[i].rssi > -67 ? 3 : nets[i].rssi > -78 ? 2 : 1;
            for (int b = 0; b < 4; b++) gfx.fillRect(x + b * 4, y + 13 - b * 3, 3, 2 + b * 3, b < bars ? c : C_DIM);
            if (!nets[i].open) { gfx.drawCircle(x + 22, y + 7, 3, c); gfx.fillRect(x + 18, y + 8, 9, 7, c); }   // padlock
            return 32;
        });
    }
} wifi;

// ---------------- reset ----------------
const char* PRIVATE_LOGINS = "/bree/passwords.txt";

void eraseFolder(const char* path) {
    std::vector<String> files;
    File d = SD.open(path);
    if (!d) return;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        String n = f.name();
        if (!f.isDirectory()) files.push_back(String(path) + "/" + n.substring(n.lastIndexOf('/') + 1));
        f.close();
    }
    d.close();
    for (auto& f : files) SD.remove(f);
}
bool cardReadable() {
    if (!sdReady()) return false;
    File d = SD.open("/bree");
    bool ok = d;
    if (d) d.close();
    return ok;
}

struct Reset : App {
    int stage = 0;                 // 0 choose, 1 confirm
    bool erase = false;
    ListView list;
    String typed;
    const char* title() override { return "Reset"; }
    bool textMode() override { return stage == 1; }
    void enter() override { stage = 0; typed = ""; list.sel = 0; list.setCount(2); }
    void run() {
        bool secured = vault::hasPassword();
        if ((erase || secured) && !cardReadable()) { toast("Insert your card first"); return; }
        net::stopSync();
        if (erase) {
            eraseFolder("/bree/notes");
            eraseFolder("/bree");
        } else if (secured) {
            vault::setAside(SD);                          // already unopenable: leave those as they are
            if (!vault::sweep(SD, false)) { vault::sweep(SD, true); toast("Couldn't unlock files. Not reset"); return; }
            SD.remove(PRIVATE_LOGINS);                    // logins are never left in plain text
            SD.remove(String(PRIVATE_LOGINS) + ".tmp");
        }
        uint8_t rotation = cfg.rot;                       // keep the screen the right way up
        nvs_flash_erase();
        nvs_flash_init();
        Preferences p; p.begin("os", false); p.putUChar("rot2", rotation); p.end();
        ESP.restart();
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { if (stage) stage = 0; else closeApp(); return; }
        if (stage == 0) {
            if (list.key(e) || e.k != K::Enter) return;
            erase = list.sel == 1; stage = 1; typed = "";
        } else if (e.k == K::Char && typed.length() < 8) typed += e.c;
        else if (e.k == K::Del && typed.length()) typed.remove(typed.length() - 1);
        else if (e.k == K::Enter) {
            typed.toLowerCase();
            if (typed == "reset") run(); else toast("Type the word reset");
            typed = "";
        }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (stage == 0) {
            list.draw(ox, [](int i) { return String(i == 0 ? "Reset, keep my files" : "Reset and erase my files"); });
            return;
        }
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_TEXT);
        gfx.drawString("Clears password, Wi-Fi, settings.", ox + 8, 20);
        gfx.setTextColor(erase ? C_RED : C_DIM);
        gfx.drawString(erase ? "Deletes notes, to-dos, contacts," : "Notes etc. are saved unencrypted.", ox + 8, 38);
        gfx.drawString(erase ? "events and logins. No undo." : "Saved logins are DELETED.", ox + 8, 54);
        gfx.setTextColor(C_TEXT);
        gfx.drawString("Type reset, then enter:", ox + 8, 78);
        gfx.drawRoundRect(ox + 8, 98, SW - 16, 24, 6, accentColor());
        gfx.drawString(typed, ox + 16, 102);
    }
} reset;
}  // namespace

App* wifiApp() { return &wifi; }
App* resetApp() { return &reset; }
