#include "extras.h"
#include "audio.h"
#include "weather.h"
#include "alarms.h"
#include <WiFi.h>
#include <WebServer.h>
#include <esp_sntp.h>
#define DISABLE_CODE_FOR_RECEIVER
#define NO_LED_FEEDBACK_CODE
#include <IRremote.hpp>

// ---------------- Wi-Fi and time ----------------
namespace {
struct Zone { const char* name; const char* tz; };
const Zone ZONES[] = {
    {"Pacific", "PST8PDT,M3.2.0,M11.1.0"}, {"Mountain", "MST7MDT,M3.2.0,M11.1.0"},
    {"Arizona", "MST7"}, {"Central", "CST6CDT,M3.2.0,M11.1.0"}, {"Eastern", "EST5EDT,M3.2.0,M11.1.0"},
    {"UK", "GMT0BST,M3.5.0/1,M10.5.0"}, {"C. Europe", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"UTC", "UTC0"}};
constexpr int NZ = 8;
int zone = -1;
bool busy = false, fetched = false;
uint32_t started = 0, syncedAt = 0;

String pref(const char* k) { Preferences p; p.begin("net", true); String v = p.getString(k, ""); p.end(); return v; }
void setPref(const char* k, const String& v) { Preferences p; p.begin("net", false); p.putString(k, v); p.end(); }
void applyZone() {
    if (zone < 0) { Preferences p; p.begin("net", true); zone = p.getUChar("zone", 0) % NZ; p.end(); }
    setenv("TZ", ZONES[zone].tz, 1);
    tzset();
}
String stamp(const char* fmt) {
    applyZone();
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    char b[32];
    strftime(b, sizeof(b), fmt, &tm);
    return b;
}
}  // namespace

namespace net {
bool timeValid() { return time(nullptr) > 1700000000; }
String clockText() {
    if (!timeValid()) return "--:--";
    String s = stamp(cfg.h12 ? "%I:%M" : "%H:%M");
    if (cfg.h12 && s[0] == '0') s.remove(0, 1);
    return s;
}
const char* ampm() { return cfg.h12 && timeValid() ? (stamp("%H").toInt() < 12 ? "AM" : "PM") : ""; }
String dateText() { return timeValid() ? stamp("%a %b %e") : String(ssid().length() ? "clock not synced" : "set Wi-Fi in Settings"); }
const char* zoneName() { applyZone(); return ZONES[zone].name; }
void cycleZone(int d) {
    applyZone();
    zone = (zone + d + NZ) % NZ;
    Preferences p; p.begin("net", false); p.putUChar("zone", zone); p.end();
    applyZone();
    alarms::reschedule();
}
String ssid() { return pref("ssid"); }
void setSsid(const String& s) { setPref("ssid", s); }
void setPass(const String& s) { setPref("pass", s); }
String pass() { return pref("pass"); }
bool syncing() { return busy; }
static bool retryLater = false;
void yieldMemory() {                  // music comes first; sync again once it stops
    if (!busy) return;
    stopSync();
    retryLater = true;
    delay(50);                        // let the weather task's stack be freed
}
void stopSync() {
    if (!busy) return;
    weather::stopFetch();
    esp_sntp_stop();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    busy = false;
    fetched = false;
}
void requestSync(bool force) {
    if (busy) return;
    if (audio::playing()) { if (force) toast("Stop the music first"); return; }   // RAM is tight with both
    if (!force && timeValid() && syncedAt && millis() - syncedAt < 6UL * 3600 * 1000 && !weather::stale()) return;
    String s = ssid();
    if (!s.length()) { if (force) toast("Set Wi-Fi name first"); return; }
    applyZone();
    WiFi.mode(WIFI_STA);
    WiFi.begin(s.c_str(), pref("pass").c_str());
    sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
    configTzTime(ZONES[zone].tz, "pool.ntp.org", "time.nist.gov");
    busy = true;
    started = millis();
}
void update() {
    if (!busy && retryLater && !audio::playing()) { retryLater = false; requestSync(); }
    if (!busy) return;
    if (fetched) { if (!weather::fetching()) stopSync(); return; }
    bool synced = sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED;
    if (!synced && millis() - started < 20000) return;
    if (synced) syncedAt = millis();
    if (WiFi.status() == WL_CONNECTED && weather::city().length()) { weather::startFetch(); fetched = true; }
    else stopSync();
}
}  // namespace net

// ---------------- shake to skip ----------------
void shakeUpdate() {
    static uint32_t last = 0, window = 0;
    static int hits = 0;
    if (!cfg.shake || !audio::playing() || audio::paused()) return;
    float x, y, z;
    if (!M5.Imu.getAccel(&x, &y, &z)) return;
    if (sqrtf(x * x + y * y + z * z) < 2.2f) return;
    uint32_t now = millis();
    if (now - window > 600) { window = now; hits = 0; }
    if (++hits >= 4 && now - last > 1500) { last = now; hits = 0; musicSkip(); }
}

namespace {
// ---------------- IR remote ----------------
struct Btn { const char* label; char key; uint8_t samsung, lg, sony; };
const Btn BTNS[] = {
    {"Power", 'p', 0x02, 0x08, 0x15}, {"Vol +", '=', 0x07, 0x02, 0x12}, {"Ch +", ']', 0x12, 0x00, 0x10},
    {"Mute", 'm', 0x0F, 0x09, 0x14},  {"Vol -", '-', 0x0B, 0x03, 0x13}, {"Ch -", '[', 0x10, 0x01, 0x11},
    {"Input", 'i', 0x01, 0x0B, 0x25}, {"Home", 'h', 0x79, 0x7C, 0x60},  {"OK", 'o', 0x68, 0x44, 0x65}};
const char* BRANDS[] = {"Samsung", "LG", "Sony"};

struct Remote : App {
    int sel = 0, brand = 0;
    float pulse[9] = {0};
    const char* title() override { return "Remote"; }
    void enter() override { IrSender.begin(44); }
    void send(int i) {
        const Btn& b = BTNS[i];
        if (brand == 0) IrSender.sendSamsung(0x07, b.samsung, 0);
        else if (brand == 1) IrSender.sendNEC(0x04, b.lg, 0);
        else IrSender.sendSony(1, b.sony, 2);
        pulse[i] = 1;
        sel = i;
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) closeApp();
        else if (e.k == K::Left) sel = (sel + 8) % 9;
        else if (e.k == K::Right) sel = (sel + 1) % 9;
        else if (e.k == K::Up) sel = (sel + 6) % 9;
        else if (e.k == K::Down) sel = (sel + 3) % 9;
        else if (e.k == K::Enter) send(sel);
        else if (e.k == K::Tab) brand = (brand + 1) % 3;
        else if (e.k == K::Char) for (int i = 0; i < 9; i++) if (BTNS[i].key == e.c) send(i);
    }
    void update(float dt) override { for (float& p : pulse) p = std::max(0.f, p - dt * 3); }
    void draw(int ox) override {
        gfx.setFont(&fonts::Font2);
        gfx.setTextDatum(middle_center);
        for (int i = 0; i < 9; i++) {
            int x = ox + 6 + (i % 3) * 78, y = 20 + (i / 3) * 32;
            int g = (int)(pulse[i] * 4);
            gfx.fillSmoothRoundRect(x + g / 2, y + g / 2, 72 - g, 28 - g, 8, i == sel ? accentColor() : C_CARD);
            if (pulse[i] > 0) gfx.drawRoundRect(x - 4 + g, y - 4 + g, 80 - 2 * g, 36 - 2 * g, 10, C_TEXT);
            gfx.setTextColor(i == sel ? C_BG : C_TEXT);
            gfx.drawString(BTNS[i].label, x + 36, y + 14);
        }
        gfx.setTextColor(C_DIM);
        gfx.drawString(String("< ") + BRANDS[brand] + " >  tab = brand", ox + SW / 2, 124);
        gfx.setTextDatum(top_left);
    }
} remote;

// ---------------- Wi-Fi file drop ----------------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><meta name=viewport content="width=device-width">
<title>File drop</title><body style="font-family:sans-serif;max-width:30em;margin:2em auto">
<h2>Send music or books to your Cardputer</h2><form method=post action=/up enctype=multipart/form-data>
<input type=file name=f multiple accept=".mp3,.flac,.ogg,.wav,.aac,.epub,.txt"> <button>Upload</button></form>)HTML";

struct Drop : App {
    WebServer* server = nullptr;
    File file;
    String code, path, last;
    int received = 0;
    bool joined = false;
    float t = 0;
    const char* title() override { return "File drop"; }
    bool keepAwake() override { return server != nullptr; }

    bool allowed() { return server->authenticate("bree", code.c_str()); }
    static String safeName(String n) {
        n = n.substring(n.lastIndexOf('/') + 1);
        n = n.substring(n.lastIndexOf('\\') + 1);
        String o;
        for (char c : n) o += strchr("\"*:<>?|", c) || (uint8_t)c < 32 ? '_' : c;
        return o;
    }
    void chunk() {
        if (!allowed()) return;          // this runs before the request handler, so check here too
        HTTPUpload& u = server->upload();
        if (u.status == UPLOAD_FILE_START) {
            String n = safeName(u.filename);
            path = "";
            String low = n; low.toLowerCase();
            bool book = low.endsWith(".epub") || low.endsWith(".txt");
            if (!(book || audio::supported(n)) || !sdReady()) return;
            path = (book ? "/books/" : "/music/") + n;
            last = n;
            file = SD.open(path + ".part", FILE_WRITE);
        } else if (u.status == UPLOAD_FILE_WRITE && file) {
            if (file.write(u.buf, u.currentSize) != u.currentSize) { file.close(); SD.remove(path + ".part"); toast("Card full?"); }
        } else if (u.status == UPLOAD_FILE_END && file) {
            file.close();
            SD.remove(path);
            if (SD.rename(path + ".part", path)) received++;
        } else if (u.status == UPLOAD_FILE_ABORTED && file) {
            file.close();
            SD.remove(path + ".part");
        }
    }
    void enter() override {
        received = 0; last = ""; joined = false; t = 0;
        if (!sdReady()) { toast("No microSD card"); return; }
        if (!net::ssid().length()) { toast("Set Wi-Fi in Settings"); return; }
        audio::stop();
        net::stopSync();
        Preferences p; p.begin("net", true);
        String s = p.getString("ssid", ""), pw = p.getString("pass", "");
        p.end();
        WiFi.mode(WIFI_STA);
        WiFi.begin(s.c_str(), pw.c_str());
        code = String(100000 + esp_random() % 900000);
        server = new WebServer(80);
        server->on("/", HTTP_GET, [this]() {
            if (!allowed()) return server->requestAuthentication();
            server->send_P(200, "text/html", PAGE);
        });
        server->on("/up", HTTP_POST, [this]() {
            if (!allowed()) return server->requestAuthentication();
            server->sendHeader("Location", "/");
            server->send(303);
        }, [this]() { chunk(); });
    }
    void leave() override {
        if (!server) return;
        if (file) { file.close(); SD.remove(path + ".part"); }
        server->stop();
        delete server;
        server = nullptr;
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
    }
    void key(const Ev& e) override { if (e.k == K::Back) closeApp(); }
    void update(float dt) override {
        t += dt;
        if (!server) return;
        if (!joined && WiFi.status() == WL_CONNECTED) { joined = true; server->begin(); }
        if (joined) server->handleClient();
    }
    void draw(int ox) override {
        gfx.setFont(&fonts::Font2);
        for (int i = 0; i < 3; i++) {        // radiating arcs
            float p = fmodf(t * 0.8f + i / 3.f, 1.f);
            if (server) gfx.drawArc(ox + 214, 50, 6 + (int)(p * 22), 5 + (int)(p * 22), 220, 320, accentColor());
        }
        gfx.setTextColor(C_TEXT);
        if (!server) { gfx.drawString("Not running", ox + 10, 40); return; }
        if (!joined) { gfx.drawString("Joining Wi-Fi...", ox + 10, 40); return; }
        gfx.drawString("In a browser on this Wi-Fi:", ox + 10, 24);
        gfx.setTextColor(accentColor()); gfx.drawString("http://" + WiFi.localIP().toString(), ox + 10, 44);
        gfx.setTextColor(C_TEXT); gfx.drawString("user: bree", ox + 10, 68);
        gfx.drawString("code: " + code, ox + 10, 86);
        gfx.setTextColor(C_DIM);
        gfx.drawString(fitText(String(received) + " received  " + last, SW - 20), ox + 10, 112);
    }
} drop;
}  // namespace

App* remoteApp() { return &remote; }
App* dropApp() { return &drop; }
