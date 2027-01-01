#include "extras.h"
#include "vault.h"
#include "weather.h"

namespace {
constexpr int MINLEN = 4, MAXLEN = 32;
bool isLocked = false, entering = false;
uint8_t fails = 0;
uint32_t waitUntil = 0;
String typed;
float sheet = 0, shakeX = 0, t = 0;

void putFails() { Preferences p; p.begin("lock", false); p.putUChar("fails", fails); p.end(); }
uint32_t penalty() { return fails < 5 ? 0 : std::min<uint32_t>(300, 30 * (fails - 4)) * 1000; }
uint32_t waitLeft() { int32_t d = waitUntil - millis(); return waitUntil && d > 0 ? d : 0; }

bool verify(const String& pw) {
    // count the attempt first, so cutting power can't dodge the penalty
    if (fails < 250) fails++;
    putFails();
    bool ok = vault::check(pw);
    if (ok) { fails = 0; putFails(); waitUntil = 0; }
    else if (penalty()) waitUntil = millis() + penalty();
    return ok;
}
// encrypt anything still in plain text (new password, card added later, interrupted run)
void protect() {
    if (sdReady() && !vault::sweep(SD, true)) toast("Some files weren't encrypted");
}
bool store(const String& pw) {
    if (!pw.length()) {          // removing: decrypt first, or the files would be lost
        if (!sdReady() || !vault::sweep(SD, false)) return false;
        vault::clear();
    } else {
        bool fresh = !vault::hasPassword();
        if (!vault::setPassword(pw)) return false;
        // with a brand new key, anything already encrypted on the card can never open: move it aside
        if (fresh && sdReady()) vault::setAside(SD);
        protect();
    }
    fails = 0;
    putFails();
    return true;
}
void dots(int ox, int y, int n) {
    int w = n * 10;
    for (int i = 0; i < n; i++) gfx.fillSmoothCircle(ox + SW / 2 - w / 2 + 5 + i * 10, y, 3, C_TEXT);
}
void centered(const char* s, int x, int y, const lgfx::IFont* font, uint16_t color) {
    gfx.setFont(font); gfx.setTextColor(color); gfx.setTextDatum(top_center);
    gfx.drawString(s, x, y);
    gfx.setTextDatum(top_left);
}
// false if the key was not an edit
bool editField(String& s, const Ev& e) {
    if (e.k == K::Char && e.c >= ' ' && (int)s.length() < MAXLEN) { s += e.c; return true; }
    if (e.k == K::Del) { if (s.length()) s.remove(s.length() - 1); return true; }
    return false;
}

// Settings > Password: current -> new -> confirm
struct Change : App {
    int stage = 0;
    String field, first;
    const char* title() override { return "Password"; }
    bool textMode() override { return true; }
    void enter() override { stage = vault::hasPassword() ? 0 : 1; field = ""; first = ""; }
    void leave() override { field = ""; first = ""; }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (editField(field, e) || e.k != K::Enter) return;
        if (stage == 0) {
            if (waitLeft()) toast("Wait before trying again");
            else if (verify(field)) stage = 1;
            else toast("Wrong password");
        } else if (stage == 1) {
            if (!field.length() && vault::hasPassword() && sdReady() && SD.exists("/bree/passwords.txt")) { toast("Delete saved logins first"); closeApp(); }
            else if (!field.length() && vault::hasPassword()) { toast(store("") ? "Password removed" : "Insert your card and retry"); closeApp(); }
            else if ((int)field.length() < MINLEN) toast("At least 4 characters");
            else { first = field; stage = 2; }
        } else {
            if (field != first) { toast("Didn't match, try again"); stage = 1; }
            else { toast(store(field) ? "Password set" : "Could not save"); closeApp(); }
        }
        field = "";
    }
    void draw(int ox) override {
        const char* q = stage == 0 ? "Current password" : stage == 1 ? "New password" : "Type it again";
        centered(q, ox + SW / 2, 34, &fonts::Font2, C_TEXT);
        gfx.drawRoundRect(ox + 20, 58, SW - 40, 28, 8, accentColor());
        gfx.setClipRect(ox + 22, 58, SW - 44, 28);
        dots(ox, 72, field.length());
        gfx.clearClipRect();
        if (stage == 1 && vault::hasPassword()) centered("empty + enter removes it", ox + SW / 2, 100, &fonts::Font2, C_DIM);
        else if (stage == 1) centered("no recovery if forgotten", ox + SW / 2, 100, &fonts::Font2, C_DIM);
    }
} changer;
}  // namespace

namespace lock {
void begin() {
    vault::begin();
    Preferences p;
    p.begin("lock", true);
    fails = p.getUChar("fails", 0);
    p.end();
    if (vault::hasPassword() && penalty()) waitUntil = millis() + penalty();
}
void engage() { vault::lock(); isLocked = true; entering = false; sheet = 0; typed = ""; }
bool locked() { return isLocked; }
bool hasPassword() { return vault::hasPassword(); }
void change() { openApp(&changer); }
void key(const Ev& e) {
    if (!entering) {
        if (e.k == K::Enter) { if (vault::hasPassword()) entering = true; else isLocked = false; }
        else if (e.k == K::Tab) {          // turn the screen until it's upright
            cfg.rot = (cfg.rot + 1) & 3;
            M5Cardputer.Display.setRotation(cfg.rot);
            M5Cardputer.Display.fillScreen(C_BG);
            cfg.save();
        }
        return;
    }
    if (e.k == K::Back) { entering = false; typed = ""; return; }
    if (waitLeft() || editField(typed, e) || e.k != K::Enter || !typed.length()) return;
    if (verify(typed)) { isLocked = false; protect(); }
    else shakeX = 1;
    typed = "";
}
void update(float dt) {
    t += dt;
    sheet += ((entering ? 1 : 0) - sheet) * (1 - expf(-dt * 14));
    shakeX = std::max(0.f, shakeX - dt * 2.5f);
}
void draw() {
    int lift = (int)(sheet * 44);
    String clock = net::clockText();
    gfx.setFont(&fonts::Font7);
    int w = gfx.textWidth(clock);
    if (cfg.lockStyle == 2 && clock.indexOf(':') > 0) {          // hours over minutes
        int c = clock.indexOf(':');
        gfx.setTextColor(C_TEXT); gfx.setTextDatum(top_right);
        gfx.drawString(clock.substring(0, c), 100, 18 - lift);
        gfx.setTextColor(accentColor());
        gfx.drawString(clock.substring(c + 1), 100, 70 - lift);
        gfx.setTextDatum(top_left);
        gfx.fillRoundRect(112, 22 - lift, 3, 92, 1, C_CARD);
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
        gfx.drawString(net::ampm(), 124, 38 - lift);
        gfx.drawString(net::dateText(), 124, 60 - lift);
    } else {
        bool ring = cfg.lockStyle == 1;
        if (ring) {                                              // turning arcs around the clock
            for (int i = 0; i < 3; i++) {
                int a = (int)(t * (24 + i * 14) + i * 120) % 360;
                gfx.fillArc(SW / 2, 64 - lift, 112 - i * 9, 110 - i * 9, a, a + 50 + i * 20, i == 1 ? accentColor() : C_CARD);
            }
        }
        centered(clock.c_str(), SW / 2, (ring ? 38 : 34) - lift, &fonts::Font7, C_TEXT);
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
        gfx.drawString(net::ampm(), SW / 2 + w / 2 + 5, (ring ? 70 : 66) - lift);
        centered(net::dateText().c_str(), SW / 2, 90 - lift, &fonts::Font2, accentColor());
    }
    if (sheet < 0.5f) {
        int bob = (int)(2 * sinf(t * 3));
        centered(vault::hasPassword() ? "enter to unlock" : "enter to open", cfg.lockStyle == 2 ? 176 : SW / 2, 114 + bob, &fonts::Font2, C_DIM);
    }
    if (sheet > 0.02f) {
        int y = SH - (int)(sheet * 78);
        int x = (int)(12 * shakeX * sinf(shakeX * 30));
        gfx.fillSmoothRoundRect(10 + x, y, SW - 20, 90, 12, C_CARD);
        if (waitLeft()) {
            char b[40];
            snprintf(b, sizeof(b), "Too many tries. Wait %us", (unsigned)(waitLeft() / 1000 + 1));
            centered(b, SW / 2 + x, y + 28, &fonts::Font2, C_RED);
        } else {
            centered(fails ? "Wrong, try again" : "Password", SW / 2 + x, y + 10, &fonts::Font2, fails ? C_RED : C_TEXT);
            gfx.setClipRect(14, y, SW - 28, 90);
            dots(x, y + 44, typed.length());
            gfx.clearClipRect();
        }
    }
}
}  // namespace lock
