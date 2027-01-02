#include "core.h"
#include "audio.h"
#include "extras.h"
#include "weather.h"
#include "vault.h"
#include "alarms.h"
#include "usbtype.h"
#include "shot.h"
#include "memreport.h"

#define SCREEN_ROTATION 0   // Tab on the lock screen overrides this
#include <SPI.h>
#include <esp_sleep.h>
#include <driver/gpio.h>

M5Canvas gfx(&M5Cardputer.Display);
Settings cfg;

static const uint16_t ACCENT_VALS[ACCENTS] = {0x4F3F, 0xFB2C, 0x8FEA, 0xFDC0, 0xC39F};
const char* ACCENT_NAMES[ACCENTS] = {"Sky", "Coral", "Mint", "Amber", "Violet"};
static const uint16_t ACCENT_DARK[ACCENTS] = {0x02B5, 0xC185, 0x0409, 0xAB00, 0x69D6};   // for light themes
uint16_t accentColor() { return (cfg.theme == 1 ? ACCENT_DARK : ACCENT_VALS)[cfg.accent % ACCENTS]; }

uint16_t C_BG, C_CARD, C_TEXT, C_DIM, C_RED;
const char* THEME_NAMES[] = {"Midnight", "Paper", "Forest", "Synthwave", "Terminal"};
void applyTheme() {
    //                              background  card    text    dim     warning
    static const uint16_t T[THEMES][5] = {{0x0000, 0x2128, 0xEF7D, 0x7BEF, 0xF9A6},
                                          {0xF7BC, 0xDEDA, 0x18E3, 0x632C, 0xB000},
                                          {0x0881, 0x19C4, 0xDF1B, 0x74CE, 0xFB2C},
                                          {0x1004, 0x30CC, 0xF73E, 0x93D6, 0xF9CB},
                                          {0x0000, 0x10C2, 0x87F0, 0x3B67, 0xFDC0}};
    const uint16_t* t = T[cfg.theme % THEMES];
    C_BG = t[0]; C_CARD = t[1]; C_TEXT = t[2]; C_DIM = t[3]; C_RED = t[4];
}

static const uint32_t SLEEP_S[] = {30, 60, 120, 300, 0};
static const uint32_t HIBER_S[] = {0, 300, 900, 3600};

void Settings::load() {
    Preferences p; p.begin("os", true);
    brightness = p.getUChar("bri2", brightness);   // new key so the dim default applies on update
    h12 = p.getUChar("h12", h12) & 1; fahrenheit = p.getUChar("degf", fahrenheit) & 1;
    rot = p.getUChar("rot2", SCREEN_ROTATION) & 3; volume = p.getUChar("vol", volume);
    accent = p.getUChar("acc", accent) % ACCENTS;
    sleepIdx = p.getUChar("slp", sleepIdx) % 5; hiberIdx = p.getUChar("hib", hiberIdx) % 4;
    shake = p.getUChar("shk", shake) & 1;
    theme = p.getUChar("thm", theme) % THEMES; lockStyle = p.getUChar("lks", lockStyle) % LOCK_STYLES;
    p.end();
    applyTheme();
}
void Settings::save() {
    Preferences p; p.begin("os", false);
    p.putUChar("bri2", brightness);
    p.putUChar("h12", h12); p.putUChar("degf", fahrenheit); p.putUChar("rot2", rot); p.putUChar("vol", volume); p.putUChar("acc", accent);
    p.putUChar("slp", sleepIdx); p.putUChar("hib", hiberIdx);
    p.putUChar("shk", shake); p.putUChar("thm", theme); p.putUChar("lks", lockStyle);
    p.end();
}

// ---------- screen memory ----------
static bool lowColor = false;
static void makeCanvas(bool low) {          // 8-bit colour needs 32 KB less
    gfx.deleteSprite();
    gfx.setColorDepth(low ? 8 : 16);
    lowColor = low;
    if (!gfx.createSprite(SW, SH) && !low) makeCanvas(true);
}
// measured decoder use: mp3 35K, flac 90-100K, ogg 160K
void freeMemoryFor(const String& ext) {
    net::yieldMemory();                     // Wi-Fi from the startup sync takes tens of KB
    size_t want = ext == "ogg" ? 200000 : 60000;
    if (!lowColor && (ext == "flac" || ESP.getFreeHeap() < want)) makeCanvas(true);   // FLAC always needs the room
}

// ---------- helpers ----------
float approach(float v, float t, float dt, float speed) {
    float n = v + (t - v) * (1.f - expf(-dt * speed));
    return fabsf(t - n) < 0.4f ? t : n;
}
String fitText(const String& s, int px) {
    if (gfx.textWidth(s) <= px) return s;
    String r = s;
    while (r.length() && gfx.textWidth(r + "..") > px) r.remove(r.length() - 1);
    return r + "..";
}
static bool sdOk = false;
bool sdReady() {
    if (sdOk) return true;
    SD.end();
    SPI.begin(40, 39, 14, 12);
    sdOk = SD.begin(12, SPI, 25000000);
    if (sdOk) { SD.mkdir("/bree"); SD.mkdir("/bree/notes"); SD.mkdir("/music"); SD.mkdir("/recordings"); SD.mkdir("/music/playlists"); SD.mkdir("/books"); }
    return sdOk;
}
String readFile(const String& path) {
    String out;
    if (sdReady() && !vault::read(SD, path, out)) {
        static String last;                 // say it once a minute, not on every reminder check
        static uint32_t at = 0;
        if (path != last || millis() - at > 60000) {
            last = path; at = millis();
            toast(path.substring(path.lastIndexOf('/') + 1) + ": " + vault::why());
        }
    }
    return out;
}
bool writeFile(const String& path, const String& data) {
    if (!sdReady()) { toast("No microSD card"); return false; }
    bool ok = vault::write(SD, path, data);
    if (!ok) { toast("Save failed - check card"); sdOk = false; }
    return ok;
}

bool writePlain(const String& path, const String& data) {
    if (!sdReady()) { toast("No microSD card"); return false; }
    return vault::write(SD, path, data, false);
}

bool ListView::key(const Ev& e) {
    if (!count) return false;
    if (e.k == K::Up)   { sel = (sel + count - 1) % count; return true; }
    if (e.k == K::Down) { sel = (sel + 1) % count; return true; }
    return false;
}
void ListView::update(float dt) {
    float want = scroll;
    if (sel * ROW < want) want = sel * ROW;
    if ((sel - VIS + 1) * ROW > want) want = (sel - VIS + 1) * ROW;
    want = std::max(0.f, std::min(want, (float)std::max(0, count - VIS) * ROW));
    scroll = approach(scroll, want, dt);
    hy = approach(hy, sel * ROW, dt, 22);
}

// ---------- toast ----------
static String toastMsg;
static uint32_t toastAt = 0;
void toast(const String& s) { toastMsg = s; toastAt = millis(); }
static void drawToast() {
    uint32_t age = millis() - toastAt;
    if (!toastMsg.length() || age > 2000) return;
    float in = std::min(1.f, age / 160.f), out = std::min(1.f, (2000 - age) / 160.f);
    float a = std::min(in, out);
    gfx.setFont(&fonts::Font2);
    int w = std::min(SW - 12, (int)gfx.textWidth(toastMsg) + 20), y = SH - (int)(26 * a);
    gfx.fillSmoothRoundRect((SW - w) / 2, y, w, 22, 11, C_TEXT);
    gfx.setTextColor(C_BG);
    gfx.setTextDatum(middle_center);
    gfx.drawString(fitText(toastMsg, w - 12), SW / 2, y + 11);
    gfx.setTextDatum(top_left);
}

// ---------- screenshots ----------
static bool shotWanted = false;
static void saveShot() {
    shotWanted = false;
    if (!sdReady()) { toast("No microSD card"); return; }
    SD.mkdir("/screenshots");
    char path[40];
    int n = 1;
    for (; n < 1000; n++) { snprintf(path, sizeof(path), "/screenshots/shot%03d.bmp", n); if (!SD.exists(path)) break; }
    if (n == 1000) { toast("Screenshot folder is full"); return; }
    File f = SD.open(path, FILE_WRITE);
    bool ok = f && writeBmp(gfx, f);
    if (f) f.close();
    if (!ok) SD.remove(path);
    toast(ok ? String("Saved shot") + n + ".bmp" : String("Screenshot failed"));
}

// ---------- launcher ----------
struct Launcher : App {
    static constexpr int N = 16;
    int sel = 0;
    float pos = 0, t = 0;
    const char* names[N] = {"Music", "Recorder", "Notes", "To-do", "Calendar", "Contacts", "Clock", "Calculator", "Weather", "Files", "Remote", "File drop", "Books", "QR code", "Passwords", "Settings"};
    const char* title() override { return ""; }      // the weather goes here
    void key(const Ev& e) override {
        if (e.k == K::Left || e.k == K::Up) sel--;
        else if (e.k == K::Right || e.k == K::Down) sel++;
        else if (e.k == K::Enter) {
            openApp(appAt((sel % N + N) % N));
        }
        else if (e.k == K::Char && isalnum((uint8_t)e.c)) startSearch(e.c);   // just start typing
    }
    void update(float dt) override {
        t += dt;
        float n = pos + (sel - pos) * (1.f - expf(-dt * 14));
        pos = fabsf(sel - n) < 0.004f ? sel : n;
    }
    static void icon(int i, int cx, int cy, float s, uint16_t fg, uint16_t bg) {
        auto v = [s](int n) { return (int)lroundf(n * s); };
        auto R = [&](int x, int y, int w, int h, uint16_t c) { gfx.fillRoundRect(cx + v(x), cy + v(y), v(w), v(h), v(2), c); };
        auto C = [&](int x, int y, int r, uint16_t c) { gfx.fillSmoothCircle(cx + v(x), cy + v(y), v(r), c); };
        switch (i) {
            case 0: R(-5, -14, 4, 22, fg); R(11, -17, 4, 22, fg); R(-5, -17, 20, 6, fg); C(-7, 9, 6, fg); C(9, 6, 6, fg); break;
            case 1: gfx.fillArc(cx, cy - v(1), v(15), v(10), 0, 180, fg);        // solid cradle
                    gfx.fillSmoothRoundRect(cx - v(7), cy - v(18), v(14), v(25), v(7), fg);
                    R(-3, 12, 7, 7, fg); R(-11, 17, 23, 5, fg); break;
            case 2: R(-12, -17, 24, 34, fg); for (int k = 0; k < 4; k++) R(-7, -10 + k * 7, k == 3 ? 9 : 14, 3, bg); break;
            case 3: for (int k = 0; k < 3; k++) { R(-15, -14 + k * 11, 7, 7, fg); R(-4, -12 + k * 11, 19, 3, fg); } break;
            case 4: R(-16, -13, 32, 29, fg); R(-10, -18, 4, 8, fg); R(6, -18, 4, 8, fg); R(-13, -6, 26, 2, bg);
                    for (int k = 0; k < 6; k++) R(-11 + (k % 3) * 9, -1 + (k / 3) * 8, 5, 5, bg); break;
            case 5: C(0, -7, 9, fg); gfx.fillArc(cx, cy + v(18), v(15), 0, 180, 360, fg); break;
            case 6: C(0, 0, 17, fg); C(0, 0, 13, bg); R(-2, -10, 4, 12, fg); R(-2, -2, 11, 4, fg); break;
            case 7: R(-13, -18, 26, 36, fg); R(-9, -14, 18, 8, bg); for (int k = 0; k < 9; k++) R(-9 + (k % 3) * 7, -2 + (k / 3) * 6, 4, 4, bg); break;
            case 9: R(-17, -13, 15, 8, fg); R(-17, -8, 34, 23, fg); R(-13, -3, 26, 2, bg); break;
            case 8: C(6, -7, 9, fg);                                               // sun behind a cloud, one colour
                    for (int k = 1; k < 6; k++) { float an = (k - 4) * PI / 4; C((int)lroundf(6 + 14 * cosf(an)), (int)lroundf(-7 + 14 * sinf(an)), 2, fg); }
                    C(-9, 5, 10, bg); C(1, 1, 13, bg); C(10, 7, 9, bg); R(-9, 5, 19, 13, bg);    // gap around the cloud
                    C(-9, 6, 8, fg); C(0, 2, 10, fg); C(9, 7, 7, fg); R(-9, 7, 19, 8, fg); break;
            case 10: gfx.fillSmoothRoundRect(cx - v(10), cy - v(8), v(21), v(29), v(6), fg);   // handset
                     C(0, 0, 6, bg); C(0, 0, 2, fg);                               // round pad
                     for (int k = 0; k < 4; k++) C(-4 + (k % 2) * 8, 10 + (k / 2) * 6, 2, bg);
                     gfx.fillArc(cx, cy - v(9), v(7), v(5), 225, 315, fg);         // signal waves
                     gfx.fillArc(cx, cy - v(9), v(13), v(11), 225, 315, fg); break;
            case 11: R(-3, -6, 6, 22, fg); gfx.fillTriangle(cx - v(12), cy - v(4), cx + v(12), cy - v(4), cx, cy - v(18), fg); R(-14, 14, 28, 5, fg); break;
            case 12: R(-16, -14, 15, 28, fg); R(1, -14, 15, 28, fg); R(-16, 14, 32, 3, fg);       // open book
                     for (int k = 0; k < 4; k++) { R(-13, -9 + k * 6, 9, 2, bg); R(4, -9 + k * 6, 9, 2, bg); } break;
            case 13: for (int k = 0; k < 3; k++) { int x = k == 1 ? 3 : -17, y = k == 2 ? 3 : -17;     // QR
                         R(x, y, 14, 14, fg); R(x + 3, y + 3, 8, 8, bg); R(x + 5, y + 5, 4, 4, fg); }
                     R(3, 3, 6, 6, fg); R(11, 11, 6, 6, fg); R(11, 3, 6, 4, fg); R(3, 12, 4, 5, fg); break;
            case 14: C(-8, 0, 10, fg); C(-10, 0, 3, bg); R(0, -3, 19, 6, fg); R(8, 3, 4, 7, fg); R(15, 3, 4, 9, fg); break;   // key
            default: for (int k = 0; k < 8; k++) C((int)lroundf(12 * cosf(k * PI / 4 + 0.2f)), (int)lroundf(12 * sinf(k * PI / 4 + 0.2f)), 4, fg);
                     C(0, 0, 12, fg); C(0, 0, 5, bg); break;
        }
    }
    void draw(int ox) override {
        int base = (int)floorf(pos);
        for (int k = base - 2; k <= base + 3; k++) {
            float d = k - pos, ad = fabsf(d);
            if (ad > 2.2f) continue;
            int i = (k % N + N) % N;
            float focus = std::max(0.f, 1.f - ad);
            int size = 46 + (int)(24 * focus), cx = ox + SW / 2 + (int)(d * 78);
            int cy = 66 - (int)(focus * (2 + 1.5f * sinf(t * 2.2f)));
            uint16_t bg = focus > 0.5f ? accentColor() : C_CARD;
            gfx.fillSmoothRoundRect(cx - size / 2, cy - size / 2, size, size, 14, bg);
            icon(i, cx, cy, size / 70.f, focus > 0.5f ? C_BG : C_DIM, bg);
        }
        int cur = (sel % N + N) % N;
        gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT); gfx.setTextDatum(top_center);
        gfx.drawString(names[cur], ox + SW / 2, 104 + (int)(fabsf(sel - pos) * 10));
        gfx.setTextDatum(top_left);
        for (int i = 0; i < N; i++) gfx.fillRoundRect(ox + SW / 2 - N * 5 + i * 10 - (i == cur ? 2 : 0), 132, i == cur ? 8 : 4, 3, 1, i == cur ? accentColor() : C_DIM);
    }
} launcher;

const char* appName(int i) { return i >= 0 && i < Launcher::N ? launcher.names[i] : nullptr; }
App* appAt(int i) {
    App* a[] = {musicApp(), recorderApp(), notesApp(), todoApp(), calendarApp(), contactsApp(), clockApp(), calculatorApp(), weatherApp(), filesApp(), remoteApp(), dropApp(), booksApp(), qrApp(), passwordsApp(), settingsApp()};
    return a[i];
}

// ---------- app stack and transitions ----------
static std::vector<App*> stack_;
static App* leaving = nullptr;
static float trans = 1.f;      // 0..1
static int transDir = 1;
static App* top() { return stack_.back(); }

void openApp(App* a) { leaving = top(); stack_.push_back(a); a->enter(); trans = 0; transDir = 1; }
void closeApp() {
    if (stack_.size() < 2) return;
    leaving = top(); leaving->leave(); stack_.pop_back(); trans = 0; transDir = -1;
}

static void statusBar(const char* title) {
    gfx.fillRect(0, 0, SW, BAR_H, C_BG);
    gfx.setFont(&fonts::Font2); gfx.setTextColor(accentColor());
    if (title[0]) gfx.drawString(fitText(title, SW - 112), 6, 0);
    else weather::statusLine();
    int b = M5Cardputer.Power.getBatteryLevel();
    b = constrain(b, 0, 100);
    gfx.drawRoundRect(SW - 28, 3, 22, 10, 2, C_DIM);
    gfx.fillRect(SW - 6, 6, 2, 4, C_DIM);
    gfx.fillRect(SW - 26, 5, 18 * b / 100, 6, b < 20 ? C_RED : C_TEXT);
    gfx.setTextColor(C_DIM);
    if (net::timeValid() && !lock::locked()) gfx.drawString(net::clockText(), SW - 96, 0);
    if (audio::playing()) {            // little bouncing bars
        for (int i = 0; i < 3; i++) {
            int h = audio::paused() ? 3 : 3 + (int)(8 * fabsf(sinf(millis() * 0.007f + i * 1.7f)));
            gfx.fillRect(SW - 46 + i * 4, 13 - h, 2, h, accentColor());
        }
    }
}

static void render() {
    gfx.fillScreen(C_BG);
    if (lock::locked()) {
        lock::draw();
        statusBar("");
        alarms::draw();
        if (shotWanted) saveShot();
        drawToast();
        gfx.pushSprite(0, 0);
        return;
    }
    if (trans < 1.f) {
        float e = 1.f - powf(1.f - trans, 3);          // ease-out cubic
        int x = (int)(e * SW);
        App* a = top();
        if (transDir > 0) {        // new screen slides over the old one
            leaving->draw(-x / 3);
            gfx.fillRect(SW - x, 0, x, SH, C_BG);
            a->draw(SW - x);
        } else {                   // old screen slides away
            a->draw(-(SW - x) / 3);
            gfx.fillRect(x, 0, SW - x, SH, C_BG);
            leaving->draw(x);
        }
    } else {
        top()->draw(0);
    }
    if (!top()->fullScreen() || trans < 1.f) statusBar(top()->title());
    drawReminder();
    alarms::draw();
    if (shotWanted) saveShot();          // before the toast, so it stays out of the picture
    drawToast();
    gfx.pushSprite(0, 0);
}

// ---------- sleep ----------
static uint32_t lastInput = 0;

static bool goDown() { return digitalRead(0) == LOW; }
static void waitGoRelease() { while (goDown()) delay(10); delay(40); }

static void fade(int from, int to) {
    for (int i = 1; i <= 16; i++) { M5Cardputer.Display.setBrightness(from + (to - from) * i / 16); delay(12); }
}

static void flushKeys();
static void goToSleep() {
    top()->onSleep();
    cfg.save();
    net::stopSync();
    lock::engage();
    trans = 1;
    fade(cfg.brightness, 0);
    M5Cardputer.Display.sleep();
    waitGoRelease();
    bool woke = false;
    // While music plays the CPU stays on with the screen off
    while (audio::playing() && !audio::paused() && !woke) {
        musicApp()->update(0);          // advances to the next track
        M5.Imu.update();
        shakeUpdate();
        int32_t due = alarms::secondsToNext();
        woke = goDown() || (due >= 0 && due <= 1);
        delay(30);
    }
    if (!woke) {
        musicApp()->onSleep();
        audio::speakerOff();
        uint64_t hiberLeft = HIBER_S[cfg.hiberIdx];       // 0 = never hibernate
        bool synced = false;
        for (;;) {
            int32_t due = alarms::secondsToNext();
            if (due >= 0 && due <= 2) break;              // time to ring
            // wake a few minutes early once to correct clock drift over Wi-Fi
            uint64_t nap = due < 0 ? 0 : (due > 240 && !synced ? due - 180 : due);
            bool toHiber = hiberLeft && (!nap || hiberLeft < nap);
            if (toHiber) nap = hiberLeft;
            gpio_wakeup_enable(GPIO_NUM_0, GPIO_INTR_LOW_LEVEL);
            esp_sleep_enable_gpio_wakeup();
            if (nap) esp_sleep_enable_timer_wakeup(nap * 1000000ULL);
            esp_light_sleep_start();
            bool timedOut = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
            esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
            gpio_wakeup_disable(GPIO_NUM_0);
            if (!timedOut || goDown()) break;
            if (toHiber) {                                // deep sleep: G0 or an alarm reboots
                SD.end();
                esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
                int32_t left = alarms::secondsToNext();
                if (left >= 0) esp_sleep_enable_timer_wakeup((uint64_t)std::max<int32_t>(1, left) * 1000000ULL);
                esp_deep_sleep_start();
            }
            if (hiberLeft) hiberLeft = hiberLeft > nap ? hiberLeft - nap : 1;
            if (alarms::secondsToNext() > 60 && !synced) {
                synced = true;
                net::requestSync(true);
                while (net::syncing() && !goDown()) { net::update(); delay(50); }
                net::stopSync();
                if (goDown()) break;
            }
        }
        audio::speakerOn();
    }
    waitGoRelease();
    M5Cardputer.Display.wakeup();
    render();
    fade(0, cfg.brightness);
    flushKeys();
    lastInput = millis();
    if (sdReady()) mem::mark("sd card");
    net::requestSync();
}

// ---------- input ----------
static String held;
static bool heldSpecial = false;
static Ev lastEv; static bool repeating = false; static uint32_t repeatAt = 0;

static void dispatch(Ev e) {
    if (alarms::ringing()) { alarms::dismiss(e.k == K::Char && e.c == 's'); return; }
    if (lock::locked()) {               // nothing gets past the lock screen
        if (e.k == K::Char && e.c == '`') e.k = K::Back;
        lock::key(e);
        return;
    }
    if (dismissReminder()) return;
    if (!top()->textMode() && e.k == K::Char) {
        if (e.c == ';') e.k = K::Up; else if (e.c == '.') e.k = K::Down;
        else if (e.c == ',') e.k = K::Left; else if (e.c == '/') e.k = K::Right;
        else if (e.c == '`') e.k = K::Back;
    }
    if (e.k == K::Char && e.c == '`') e.k = K::Back;
    top()->key(e);
}
static void emit(Ev e) { lastEv = e; repeating = true; repeatAt = millis() + 420; dispatch(e); }

static void pollKeys() {
    auto& kb = M5Cardputer.Keyboard;
    if (kb.isChange()) {
        lastInput = millis();
        if (!kb.isPressed()) { held = ""; heldSpecial = false; repeating = false; return; }
        auto s = kb.keysState();
        if (s.ctrl) {                       // Ctrl+P = screenshot, Ctrl+M = memory report
            for (char c : s.word) if (c == ' ' || c == 'x' || c == 'X') {    // music controls
                if (held.indexOf(c) < 0) musicKey(c != ' ');
                held = " xX"; repeating = false;
                return;
            }
            for (char c : s.word) if (c == 'm' || c == 'M') {
                if (held.indexOf(c) < 0) { mem::mark("ctrl+m"); mem::snapshot(); toast(sdReady() && mem::write(SD) ? "Saved memory.txt" : "No microSD card"); }
                held = "mM"; repeating = false;
                return;
            }
            for (char c : s.word) if (c == 'p' || c == 'P') {
                if (held.indexOf(c) < 0) shotWanted = true;
                held = "pP"; repeating = false;
                return;
            }
        }
        bool special = s.enter || s.del || s.tab || s.up || s.down || s.left || s.right || s.esc;
        if (special && !heldSpecial) {
            if (s.esc) emit({K::Back}); else if (s.up) emit({K::Up}); else if (s.down) emit({K::Down});
            else if (s.left) emit({K::Left}); else if (s.right) emit({K::Right});
            else if (s.enter) emit({K::Enter}); else if (s.del) emit({K::Del}); else emit({K::Tab});
        }
        heldSpecial = special;
        String now;
        if (!s.fn) for (char c : s.word) { now += c; if (held.indexOf(c) < 0 && c != '\t') emit({K::Char, c}); }
        held = now;
    } else if (repeating && kb.isPressed() && (int32_t)(millis() - repeatAt) >= 0) {
        if (lastEv.k != K::Enter && lastEv.k != K::Back) dispatch(lastEv);
        repeatAt = millis() + 70;
        lastInput = millis();
    }
}

// throw away anything typed while the screen was off
static void flushKeys() {
    for (int i = 0; i < 64; i++) M5Cardputer.update();
    M5Cardputer.Keyboard.isChange();
    held = ""; heldSpecial = false; repeating = false;
}

static void bootAnimation() {
    for (int f = 0; f <= 45; f++) {
        float p = f / 45.f, e = 1 - powf(1 - p, 3);
        gfx.fillScreen(C_BG);
        for (int i = 0; i < 3; i++) gfx.fillArc(SW / 2, 52, 30 - i * 8, 27 - i * 8, i * 120 + e * 360, i * 120 + e * 360 + 60 + e * 240, accentColor());
        gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT); gfx.setTextDatum(top_center);
        gfx.drawString(OS_NAME, SW / 2, 92 + (int)((1 - e) * 50));
        gfx.setTextDatum(top_left);
        gfx.pushSprite(0, 0);
        delay(16);
    }
    delay(250);
}

void setup() {
    auto m5cfg = M5.config();
    mem::mark("power on");
    M5Cardputer.begin(m5cfg, true);
    mem::mark("hardware ready");
    pinMode(0, INPUT_PULLUP);
    cfg.load();
    M5Cardputer.Display.setRotation(cfg.rot);
    M5Cardputer.Display.setBrightness(cfg.brightness);
    gfx.setColorDepth(16);
    if (!gfx.createSprite(SW, SH)) { M5Cardputer.Display.print("Out of memory"); while (true) delay(1000); }
    mem::mark("screen buffer");
    audio::begin();
    mem::mark("audio");
    weather::begin();
    alarms::begin();
    lock::begin();
    mem::mark("apps");
    usbtype::begin();
    mem::mark("usb keyboard");
    lock::engage();
    M5Cardputer.Speaker.setVolume(cfg.volume);
    stack_.push_back(&launcher);
    auto cause = esp_sleep_get_wakeup_cause();
    if (cause == ESP_SLEEP_WAKEUP_EXT0) waitGoRelease();
    else if (cause != ESP_SLEEP_WAKEUP_TIMER) bootAnimation();   // timer = an alarm woke us
    if (!sdReady()) toast("No microSD card");
    lastInput = millis();
    net::requestSync();
}

void loop() {
    static uint32_t prev = millis(), goAt = 0;
    static bool goWas = false;
    uint32_t now = millis();
    float dt = std::min(0.05f, (now - prev) / 1000.f);
    prev = now;

    M5Cardputer.update();
    if (trans >= 1.f || top()->textMode()) pollKeys();   // don't drop fast typing

    // short press of G0 = sleep now (acts on release)
    bool go = goDown();
    if (go && !goWas) goAt = now;
    if (!go && goWas && now - goAt > 30) {
        if (alarms::ringing()) alarms::dismiss(false);
        else if (!lock::locked() && top()->keepAwake()) toast("Close this screen first");
        else { goToSleep(); goWas = false; prev = millis(); return; }
    }
    goWas = go;

    if (trans < 1.f) trans = std::min(1.f, trans + dt / 0.28f);
    if (lock::locked()) lock::update(dt);
    else { top()->update(dt); if (!top()->keepAwake()) checkReminders(); }   // never beep over the mic
    if (lock::locked() || top() != musicApp()) musicApp()->update(0);   // auto-advance in background
    net::update();
    static bool wasSyncing = false;
    if (net::syncing() != wasSyncing) { wasSyncing = !wasSyncing; mem::mark(wasSyncing ? "wifi on" : "wifi off"); }
    if (lowColor && !audio::playing()) makeCanvas(false);     // full colour again
    alarms::update();
    if (alarms::ringing()) lastInput = millis();
    shakeUpdate();
    render();

    if (!lock::locked() && top()->keepAwake()) lastInput = millis();
    uint32_t limit = SLEEP_S[cfg.sleepIdx];
    if (limit && !lock::locked()) limit = std::max(limit, top()->minAwake());
    if (limit && millis() - lastInput > limit * 1000) { goToSleep(); prev = millis(); }
    delay(8);
}
