// Saved logins. Always encrypted: without a device password this app stays shut.
#include "core.h"
#include "extras.h"
#include "vault.h"
#include "usbtype.h"

namespace {
const char* PATH = "/bree/passwords.txt";
const char* FIELD[4] = {"Name", "User", "Password", "Note"};
struct Login { String f[4]; };
std::vector<Login> all;
bool loaded = false;

void hint(int ox, const char* a, const char* b = "") {
    gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
    gfx.drawString(a, ox + 10, 50);
    gfx.drawString(b, ox + 10, 70);
}
bool load() {
    all.clear(); loaded = false;
    if (!sdReady()) { toast("No microSD card"); return false; }
    String data;
    if (!vault::read(SD, PATH, data)) { toast("Can't read saved logins"); return false; }
    int a = 0;
    while (a < (int)data.length()) {
        int end = data.indexOf('\n', a);
        if (end < 0) end = data.length();
        Login l;
        for (int i = 0, p = a; i < 4 && p <= end; i++) {
            int t = data.indexOf('\t', p);
            if (t < 0 || t > end) t = end;
            l.f[i] = data.substring(p, t);
            p = t + 1;
        }
        if (end > a) all.push_back(l);
        a = end + 1;
    }
    return loaded = true;
}
bool store() {
    if (!loaded || !vault::hasPassword()) return false;
    if (all.empty()) { SD.remove(PATH); SD.remove(String(PATH) + ".tmp"); return true; }
    String s;
    for (auto& l : all) s += l.f[0] + "\t" + l.f[1] + "\t" + l.f[2] + "\t" + l.f[3] + "\n";
    return writeFile(PATH, s);
}
String randomPassword() {
    static const char SET[] = "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789!@#$%*-_";
    String s;
    for (int i = 0; i < 16; i++) s += SET[esp_random() % (sizeof(SET) - 1)];
    return s;
}

struct LoginCard : App {
    Login l;
    int index = -1, sel = 0;
    bool show = false;
    float hy = 0;
    Confirm confirm;
    uint32_t replaceAt = 0;
    const char* title() override { return "Login"; }
    void enter() override { sel = 0; hy = 0; show = false; }
    void leave() override { show = false; }
    void onSleep() override { show = false; }
    uint32_t minAwake() override { return 120; }
    void keep() {
        if (!l.f[0].length()) { toast("Add a name to save"); return; }
        if (index < 0) { all.push_back(l); index = all.size() - 1; }
        else if (index < (int)all.size()) all[index] = l;
        store();
    }
    static void save(const String& text);
    void send(int what) {                     // 1 user, 2 password, 3 both
        if (!usbtype::connected()) { toast("Plug into a computer first"); return; }
        if (what & 1) usbtype::type(l.f[1]);
        if (what == 3) usbtype::tab();
        if (what & 2) usbtype::type(l.f[2]);
        toast("Typed");
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (e.k == K::Up) sel = (sel + 3) % 4;
        else if (e.k == K::Down || e.k == K::Tab) sel = (sel + 1) % 4;
        else if (e.k == K::Enter) editText(FIELD[sel], l.f[sel], save, 60);
        else if (e.k != K::Char) return;
        else if (e.c == 's') show = !show;
        else if (e.c == 'u') send(1);
        else if (e.c == 'p') send(2);
        else if (e.c == 'b') send(3);
        else if (e.c == 'g') {
            if (l.f[2].length() && millis() - replaceAt > 2500) { replaceAt = millis(); toast("Press g again to replace it"); return; }
            l.f[2] = randomPassword(); sel = 2; show = true; replaceAt = 0;
            keep();
        }
    }
    void update(float dt) override { hy = approach(hy, sel * 26, dt, 20); }
    void draw(int ox) override {
        gfx.fillSmoothRoundRect(ox + 4, 18 + (int)hy, SW - 8, 25, 6, C_CARD);
        for (int i = 0; i < 4; i++) {
            gfx.setFont(&fonts::Font0); gfx.setTextColor(accentColor());
            gfx.drawString(FIELD[i], ox + 10, 20 + i * 26);
            String v = l.f[i];
            if (!v.length()) v = "-";
            else if (i == 2 && !show) v = "********";
            gfx.setFont(&fonts::Font2); gfx.setTextColor(l.f[i].length() ? C_TEXT : C_DIM);
            gfx.drawString(fitText(v, SW - 24), ox + 10, 28 + i * 26);
        }
        gfx.setFont(&fonts::Font0); gfx.setTextColor(C_DIM);
        gfx.drawString("s show  u/p/b type  g new", ox + 10, 124);
    }
} loginCard;
void LoginCard::save(const String& text) {
    String s = text; s.replace("\t", " "); s.replace("\n", " ");
    if (loginCard.sel != 2) s.trim();
    loginCard.l.f[loginCard.sel] = s;
    loginCard.keep();
}

struct Passwords : App {
    ListView list;
    Confirm confirm;
    const char* title() override { return "Passwords"; }
    uint32_t minAwake() override { return 120; }
    void enter() override {
        loaded = false;
        if (vault::hasPassword() && load()) list.setCount(all.size());
    }
    void open(int i) {
        loginCard.index = i;
        loginCard.l = i < 0 ? Login() : all[i];
        openApp(&loginCard);
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (!vault::hasPassword()) { if (e.k == K::Enter) lock::change(); return; }
        if (!loaded && !load()) return;
        list.setCount(all.size());
        if (list.key(e)) return;
        if (e.k == K::Char && e.c == 'n') {
            if (all.size() >= 100) toast("List is full");
            else open(-1);
        } else if (all.empty()) return;
        else if (e.k == K::Enter) open(list.sel);
        else if (e.k == K::Del && confirm.ask(list.sel)) { all.erase(all.begin() + list.sel); store(); list.setCount(all.size()); }
    }
    void update(float dt) override { list.setCount(loaded ? all.size() : 0); list.update(dt); }
    void draw(int ox) override {
        if (!vault::hasPassword()) { hint(ox, "Logins are stored encrypted.", "Enter = set a password first"); return; }
        if (!loaded) { hint(ox, "Saved logins unavailable"); return; }
        if (all.empty()) { hint(ox, "n = new login"); return; }
        list.draw(ox, [](int i) { return all[i].f[0]; });
    }
} passwords;
}  // namespace

App* passwordsApp() { return &passwords; }
