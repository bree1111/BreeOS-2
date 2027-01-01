#include "alarms.h"
#include "extras.h"
#include "audio.h"
#include <esp_private/esp_clk.h>

namespace {
constexpr int MAXA = 5;
struct Alarm { uint8_t used, on, repeat, hour, minute; int64_t next; };
Alarm al[MAXA] = {};
// the RTC counter runs through sleep and is not moved by clock syncs
RTC_DATA_ATTR int64_t countdownEnd = 0;       // microseconds, 0 = not running
RTC_DATA_ATTR int64_t snoozeEnd = 0;
bool isRinging = false;
const char* why = "";
uint32_t ringAt = 0, beepAt = 0;

int64_t rtc() { return (int64_t)esp_clk_rtc_time(); }
void store() { Preferences p; p.begin("alarm", false); p.putBytes("a", al, sizeof(al)); p.end(); }
int64_t following(const Alarm& a) {
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    tm.tm_hour = a.hour; tm.tm_min = a.minute; tm.tm_sec = 0; tm.tm_isdst = -1;
    struct tm want = tm;
    time_t t = mktime(&tm);
    if (t <= now) { tm = want; tm.tm_mday++; t = mktime(&tm); }
    return t;
}
void ring(const char* reason) {
    why = reason;
    isRinging = true;
    ringAt = millis(); beepAt = 0;
    if (audio::playing() && !audio::paused()) audio::togglePause();
}
String clockLabel(int h, int m) {
    char b[12];
    if (cfg.h12) snprintf(b, sizeof(b), "%d:%02d %s", (h + 11) % 12 + 1, m, h < 12 ? "AM" : "PM");
    else snprintf(b, sizeof(b), "%02d:%02d", h, m);
    return b;
}

struct Clock : App {
    ListView list;
    Confirm confirm;
    int minutes = 5, editing = -1, field = 0;
    Alarm draft;
    const char* title() override { return editing >= 0 ? "Set alarm" : "Clock"; }
    void enter() override { editing = -1; refresh(); }
    int count() { int n = 0; for (auto& a : al) n += a.used; return n; }
    int slot(int row) { for (int i = 0; i < MAXA; i++) if (al[i].used && !row--) return i; return -1; }
    void refresh() { list.setCount(2 + count()); }        // timer, new alarm, alarms
    String remaining() {
        int s = std::max<int64_t>(0, (countdownEnd - rtc() + 999999) / 1000000);
        char b[16];
        snprintf(b, sizeof(b), "%d:%02d", s / 60, s % 60);
        return b;
    }
    void key(const Ev& e) override {
        if (editing >= 0) {
            if (e.k == K::Back) editing = -1;
            else if (e.k == K::Left) field = (field + 2) % 3;
            else if (e.k == K::Right) field = (field + 1) % 3;
            else if (e.k == K::Up || e.k == K::Down) {
                int d = e.k == K::Up ? 1 : -1;
                if (field == 0) draft.hour = (draft.hour + 24 + d) % 24;
                else if (field == 1) draft.minute = (draft.minute + 60 + d) % 60;
                else draft.repeat = !draft.repeat;
            } else if (e.k == K::Enter) {
                draft.used = draft.on = 1;
                draft.next = net::timeValid() ? following(draft) : 0;
                al[editing] = draft; store(); editing = -1; refresh();
                if (!net::timeValid()) toast("Sync the clock for alarms");
            }
            return;
        }
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e)) return;
        int i = list.sel;
        if (i == 0) {
            if (e.k == K::Enter) countdownEnd = countdownEnd ? 0 : rtc() + minutes * 60000000LL;
            else if ((e.k == K::Left || e.k == K::Right) && !countdownEnd) minutes = constrain(minutes + (e.k == K::Right ? 1 : -1), 1, 180);
        } else if (i == 1) {
            if (e.k != K::Enter) return;
            for (int s = 0; s < MAXA; s++) if (!al[s].used) { editing = s; field = 0; draft = {1, 1, 1, 7, 0, 0}; return; }
            toast("5 alarms max");
        } else {
            int s = slot(i - 2);
            if (s < 0) return;
            if (e.k == K::Enter) { al[s].on = !al[s].on; al[s].next = al[s].on && net::timeValid() ? following(al[s]) : 0; store(); }
            else if (e.k == K::Char && e.c == 'e') { editing = s; field = 0; draft = al[s]; }
            else if (e.k == K::Del && confirm.ask(s)) { al[s] = {}; store(); refresh(); }
        }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (editing >= 0) {
            String h = cfg.h12 ? String((draft.hour + 11) % 12 + 1) : String(draft.hour);
            char m[3]; snprintf(m, sizeof(m), "%02d", draft.minute);
            String parts[3] = {h + (cfg.h12 ? (draft.hour < 12 ? "am" : "pm") : "h"), m, draft.repeat ? "daily" : "once"};
            int x[3] = {16, 98, 164};
            gfx.setFont(&fonts::Font4);
            for (int i = 0; i < 3; i++) {
                if (i == field) gfx.fillSmoothRoundRect(ox + x[i] - 6, 48, gfx.textWidth(parts[i]) + 12, 34, 8, accentColor());
                gfx.setTextColor(i == field ? C_BG : C_TEXT);
                gfx.drawString(parts[i], ox + x[i], 53);
            }
            gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
            gfx.drawString(", / pick   ; . change   enter save", ox + 8, 104);
            return;
        }
        list.draw(ox, [this](int i) -> String {
            if (i == 0) return countdownEnd ? "Timer  " + remaining() + "  (enter stops)" : "Timer  < " + String(minutes) + " min >  enter";
            if (i == 1) return String("+ New alarm");
            const Alarm& a = al[slot(i - 2)];
            return clockLabel(a.hour, a.minute) + (a.repeat ? "  daily" : "  once") + (a.on ? "" : "  off");
        });
    }
} clockUi;
}  // namespace

namespace alarms {
void begin() {
    Preferences p; p.begin("alarm", true);
    if (p.getBytesLength("a") == sizeof(al)) p.getBytes("a", al, sizeof(al));
    p.end();
}
void reschedule() {
    if (!net::timeValid()) return;
    for (auto& a : al) if (a.used && a.on) a.next = following(a);
    store();
}
void update() {
    if (countdownEnd && rtc() >= countdownEnd) { countdownEnd = 0; ring("Timer done"); }
    if (snoozeEnd && rtc() >= snoozeEnd) { snoozeEnd = 0; ring("Alarm"); }
    if (net::timeValid()) {
        int64_t now = time(nullptr);
        bool changed = false;
        for (auto& a : al) {
            if (!a.used || !a.on) continue;
            if (!a.next) { a.next = following(a); changed = true; }
            if (now < a.next) continue;
            if (now - a.next < 600) ring("Alarm");
            if (a.repeat) a.next = following(a); else { a.on = 0; a.next = 0; }
            changed = true;
        }
        if (changed) store();
    }
    if (!isRinging) return;
    if (millis() - ringAt > 60000) { dismiss(false); return; }
    if (millis() - beepAt > 900 && !M5Cardputer.Mic.isRecording()) {    // silent while recording
        beepAt = millis();
        M5Cardputer.Speaker.setVolume(std::max<int>(cfg.volume, 160));
        M5Cardputer.Speaker.tone(1568, 140, 1, true);
        M5Cardputer.Speaker.tone(2093, 200, 1, false);
    }
}
bool ringing() { return isRinging; }
void dismiss(bool snooze) {
    isRinging = false;
    M5Cardputer.Speaker.stop(1);
    M5Cardputer.Speaker.setVolume(cfg.volume);
    if (snooze) { snoozeEnd = rtc() + 5 * 60000000LL; toast("Snoozed 5 min"); }
}
void draw() {
    if (!isRinging) return;
    float p = fabsf(sinf(millis() * 0.006f));
    gfx.fillSmoothRoundRect(8, 20, SW - 16, 108, 14, C_CARD);
    gfx.drawRoundRect(8, 20, SW - 16, 108, 14, accentColor());
    gfx.fillSmoothCircle(SW / 2, 50, 12 + (int)(8 * p), accentColor());
    gfx.setTextDatum(top_center);
    gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT); gfx.drawString(why, SW / 2, 74);
    gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM); gfx.drawString("s = snooze   any key = stop", SW / 2, 104);
    gfx.setTextDatum(top_left);
}
int32_t secondsToNext() {
    int64_t best = -1;
    auto take = [&](int64_t s) { s = std::max<int64_t>(s, 1); if (best < 0 || s < best) best = s; };
    if (countdownEnd) take((countdownEnd - rtc()) / 1000000);
    if (snoozeEnd) take((snoozeEnd - rtc()) / 1000000);
    if (net::timeValid()) for (auto& a : al) if (a.used && a.on && a.next) take(a.next - time(nullptr));
    return best;
}
}  // namespace alarms
App* clockApp() { return &clockUi; }
