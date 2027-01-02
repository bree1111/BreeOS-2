#pragma once
#include <Arduino.h>
#include <M5Cardputer.h>
#include <SD.h>
#include <Preferences.h>
#include <vector>
#include <algorithm>

#define OS_NAME "BreeOS 2"

constexpr int SW = 240, SH = 135;
constexpr int BAR_H = 16;              // status bar height

extern M5Canvas gfx;                   // the one frame buffer

// ---------- input ----------
enum class K { Char, Enter, Del, Tab, Up, Down, Left, Right, Back };
struct Ev { K k; char c = 0; };

// ---------- theme & settings ----------
struct Settings {
    uint8_t brightness = 40, volume = 128, accent = 0;
    uint8_t sleepIdx = 2, hiberIdx = 2, shake = 1;
    uint8_t h12 = 0, fahrenheit = 1, rot = 0, theme = 0, lockStyle = 0;
    void load();
    void save();
};
extern Settings cfg;
uint16_t accentColor();
extern uint16_t C_BG, C_CARD, C_TEXT, C_DIM, C_RED;    // set by applyTheme()
constexpr int THEMES = 5, LOCK_STYLES = 3;
extern const char* THEME_NAMES[];
void applyTheme();
extern const char* ACCENT_NAMES[];
constexpr int ACCENTS = 5;

// ---------- app framework ----------
struct App {
    virtual const char* title() = 0;
    virtual void enter() {}
    virtual void leave() {}
    virtual void key(const Ev& e) = 0;
    virtual void update(float dt) {}
    virtual void draw(int ox) = 0;      // ox = horizontal offset, used by transitions
    virtual bool textMode() { return false; }  // true: ; . , / type characters
    virtual void onSleep() {}           // save work here
    virtual bool keepAwake() { return false; }
    virtual uint32_t minAwake() { return 0; }   // seconds before auto sleep, if longer than the setting
    virtual bool fullScreen() { return false; } // no status bar
    virtual ~App() {}
};
void openApp(App* a);                   // push with slide-in
void closeApp();                        // pop with slide-out
void toast(const String& s);

// ---------- helpers ----------
float approach(float v, float target, float dt, float speed = 16.f);
String fitText(const String& s, int px); // truncate with .. using current font
bool sdReady();
String readFile(const String& path);
bool writeFile(const String& path, const String& data);

// Animated, scrolling selection list
struct ListView {
    int sel = 0, count = 0;
    float hy = 0, scroll = 0;
    static constexpr int ROW = 20, TOP = BAR_H + 2, VIS = 5;
    void setCount(int n) { count = n; if (sel >= n) sel = n - 1; if (sel < 0) sel = 0; }
    bool key(const Ev& e);
    void update(float dt);
    // label(i) gives row text; deco(i,x,y) may draw on top and returns left indent
    template <class L, class D>
    void draw(int ox, L label, D deco) {
        gfx.setClipRect(0, TOP, SW, SH - TOP);
        if (count) gfx.fillSmoothRoundRect(ox + 4, TOP + (int)(hy - scroll), SW - 14, ROW - 2, 5, accentColor());
        gfx.setFont(&fonts::Font2);
        for (int i = 0; i < count; i++) {
            int y = TOP + i * ROW - (int)scroll;
            if (y < TOP - ROW || y > SH) continue;
            gfx.setTextColor(i == sel ? C_BG : C_TEXT);
            int indent = deco(i, ox + 10, y);
            gfx.drawString(fitText(label(i), SW - 28 - indent), ox + 10 + indent, y + 1);
        }
        if (count > VIS) {
            int h = SH - TOP - 4, th = std::max(8, h * VIS / count);
            gfx.fillRoundRect(ox + SW - 6, TOP + (int)(scroll / ((count - VIS) * ROW) * (h - th)), 3, th, 1, C_DIM);
        }
        gfx.clearClipRect();
    }
    template <class L>
    void draw(int ox, L label) { draw(ox, label, [](int, int, int) { return 0; }); }
};

// "Press del again" style confirmation
struct Confirm {
    int what = -1; uint32_t at = 0;
    bool ask(int id) {
        if (what == id && millis() - at < 2500) { what = -1; return true; }
        what = id; at = millis(); toast("Press del again to delete");
        return false;
    }
};

// ---------- cross-module ----------
void musicSkip();
void checkReminders();
bool drawReminder();                    // overlay; false if none showing
bool dismissReminder();

// ---------- apps ----------
void editText(const char* title, const String& initial, void (*save)(const String&), int max);
bool writePlain(const String& path, const String& data);   // never encrypted (music lists)
App* calendarApp();
App* wifiApp();
App* resetApp();
App* booksApp();
App* qrApp();
App* passwordsApp();
void musicLibrary(std::vector<String>& out);    // every playable file in /music
void musicPlayFile(const String& path);         // open the player on this song
void startSearch(char first);
App* appAt(int i);                              // home screen apps, by position
const char* appName(int i);                     // nullptr past the end
void musicRelease();                     // something else is taking over the speaker
App* calculatorApp();
App* filesApp();
App* notesApp();
App* todoApp();
App* contactsApp();
App* musicApp();
void musicKey(bool stop);       // pause/resume or stop from anywhere
App* recorderApp();
App* settingsApp();
