#include "extras.h"
#include "audio.h"
#include "weather.h"
#include "vault.h"

namespace {
// ---------------- multi-line text editor (used by all three apps) ----------------
struct Editor : App {
    static constexpr int COLS = 38, ROWS = 10, MAXLEN = 4000;
    String text, name;
    int cur = 0, maxLen = MAXLEN;
    bool dirty = false, multiline = true;
    float cx = 6, cy = 20, t = 0;
    void (*done)(const String&) = nullptr;

    void open(const String& title_, const String& initial, void (*save)(const String&), bool multi = true, int max = MAXLEN) {
        name = title_; text = initial; cur = text.length(); done = save; multiline = multi; maxLen = max; dirty = false;
        openApp(this);
    }
    const char* title() override { return name.c_str(); }
    bool textMode() override { return true; }
    void commit() { if (dirty && done) { done(text); dirty = false; } }
    void onSleep() override { commit(); }

    // start offset of every visual line
    std::vector<int> lines() {
        std::vector<int> v{0};
        int col = 0;
        for (int i = 0; i < (int)text.length(); i++) {
            if (text[i] == '\n') { v.push_back(i + 1); col = 0; }
            else if (++col == COLS) { v.push_back(i + 1); col = 0; }
        }
        return v;
    }
    static int lineOf(const std::vector<int>& v, int pos) {
        int l = 0;
        while (l + 1 < (int)v.size() && v[l + 1] <= pos) l++;
        return l;
    }
    void insert(char c) {
        if ((int)text.length() >= maxLen) { toast("Full"); return; }
        text = text.substring(0, cur) + c + text.substring(cur);
        cur++; dirty = true;
    }
    void key(const Ev& e) override {
        auto v = lines();
        int l = lineOf(v, cur), col = cur - v[l];
        switch (e.k) {
            case K::Back: commit(); closeApp(); break;
            case K::Char: insert(e.c); break;
            case K::Tab: insert(' '); insert(' '); break;
            case K::Enter: if (multiline) insert('\n'); else { commit(); closeApp(); } break;
            case K::Del: if (cur) { text.remove(cur - 1, 1); cur--; dirty = true; } break;
            case K::Left: if (cur) cur--; break;
            case K::Right: if (cur < (int)text.length()) cur++; break;
            case K::Up: case K::Down: {
                int n = l + (e.k == K::Up ? -1 : 1);
                if (n < 0 || n >= (int)v.size()) break;
                int end = n + 1 < (int)v.size() ? v[n + 1] - 1 : text.length();
                cur = std::min(v[n] + col, end);
            } break;
        }
    }
    void update(float dt) override { t += dt; }
    void draw(int ox) override {
        auto v = lines();
        int l = lineOf(v, cur), first = std::max(0, l - (ROWS - 1));
        gfx.setFont(&fonts::Font0); gfx.setTextColor(C_TEXT);
        for (int r = 0; r < ROWS && first + r < (int)v.size(); r++) {
            int a = v[first + r], b = first + r + 1 < (int)v.size() ? v[first + r + 1] : text.length();
            String s = text.substring(a, b); s.replace("\n", "");
            gfx.drawString(s, ox + 6, 20 + r * 11);
        }
        float wx = 6 + (cur - v[l]) * 6, wy = 20 + (l - first) * 11;
        cx += (wx - cx) * 0.45f; cy += (wy - cy) * 0.45f;   // gliding cursor
        if (fmodf(t, 1.f) < 0.65f) gfx.fillRect(ox + (int)roundf(cx), (int)roundf(cy) - 1, 2, 10, accentColor());
    }
} editor;

void emptyHint(int ox, const char* s) {
    gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
    gfx.drawString(s, ox + 10, 110);
}
String clean(String s) { s.replace("|", "/"); s.replace("\n", " "); s.replace("\r", ""); return s; }
std::vector<String> splitLines(const String& s) {
    std::vector<String> v;
    int a = 0;
    while (a < (int)s.length()) {
        int b = s.indexOf('\n', a);
        if (b < 0) b = s.length();
        if (b > a) v.push_back(s.substring(a, b));
        a = b + 1;
    }
    return v;
}

// ---------------- notes ----------------
struct Notes : App {
    struct N { String path, title; };
    std::vector<N> items;
    ListView list;
    Confirm confirm;
    String editing;
    const char* title() override { return "Notes"; }
    void refresh() {
        items.clear();
        if (sdReady()) {
            File d = SD.open("/bree/notes");
            for (File f = d.openNextFile(); f && items.size() < 100; f = d.openNextFile()) {
                String n = f.name(); n = n.substring(n.lastIndexOf('/') + 1);
                if (n.endsWith(".txt")) {
                    String body = readFile("/bree/notes/" + n);
                    int nl = body.indexOf('\n');
                    String first = body.substring(0, std::min(40, nl < 0 ? (int)body.length() : nl));
                    items.push_back({"/bree/notes/" + n, first.length() ? first : String("(untitled)")});
                }
                f.close();
            }
        }
        std::sort(items.begin(), items.end(), [](const N& a, const N& b) { return a.path > b.path; });
        list.setCount(items.size() + 1);
    }
    void enter() override { refresh(); }
    static void save(const String& text);
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e)) return;
        int i = list.sel - 1;
        if (e.k == K::Enter || (e.k == K::Char && e.c == 'n')) {
            if (!sdReady()) { toast("No microSD card"); return; }
            if (i < 0 || e.k == K::Char) {
                char p[40];
                for (int n = 1; n < 10000; n++) { snprintf(p, sizeof(p), "/bree/notes/n%04d.txt", n); if (!SD.exists(p)) break; }
                editing = p;
                editor.open("New note", "", save);
            } else {
                String body = readFile(items[i].path);
                if (body.length() > Editor::MAXLEN) { toast("Too big to edit here"); return; }
                editing = items[i].path;
                editor.open("Edit note", body, save);
            }
        } else if (e.k == K::Del && i >= 0 && confirm.ask(i)) {
            SD.remove(items[i].path); refresh();
        }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        list.draw(ox, [this](int i) { return i == 0 ? String("+ New note") : items[i - 1].title; });
        if (items.empty()) emptyHint(ox, "` saves and goes back");
    }
} notes;
void Notes::save(const String& text) { if (writeFile(notes.editing, text)) notes.refresh(); }

// ---------------- to-do ----------------
struct T { bool done; String text; time_t due; float anim; };

std::vector<T> loadTodos() {
    std::vector<T> v;
    for (auto& l : splitLines(readFile("/bree/todo.txt"))) {
        if (l.length() <= 2) continue;
        int bar = l.indexOf('|', 2);
        String text = l.substring(2, bar < 0 ? l.length() : bar);
        time_t due = bar < 0 ? 0 : (time_t)strtoll(l.c_str() + bar + 1, nullptr, 10);
        v.push_back({l[0] == '1', text, due, l[0] == '1' ? 1.f : 0.f});
    }
    return v;
}
// "HH:MM" = next time the clock reads that; "MM-DD HH:MM" = that date
time_t parseDue(const String& in, time_t now) {
    String s = in;
    s.trim(); s.toLowerCase();
    int half = 0;                       // 0 = 24h, 1 = am, 2 = pm
    if (s.endsWith("am") || s.endsWith("pm")) { half = s.endsWith("pm") ? 2 : 1; s.remove(s.length() - 2); }
    struct tm tm;
    localtime_r(&now, &tm);
    int mo, d, h, m;
    char extra;
    bool dated = sscanf(s.c_str(), "%d-%d %d:%d %c", &mo, &d, &h, &m, &extra) == 4;
    if (!dated && sscanf(s.c_str(), "%d:%d %c", &h, &m, &extra) != 2) return 0;
    if (half) {
        if (h < 1 || h > 12) return 0;
        h = h % 12 + (half == 2 ? 12 : 0);
    }
    if (h < 0 || h > 23 || m < 0 || m > 59) return 0;
    if (dated) {
        if (mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
        tm.tm_mon = mo - 1; tm.tm_mday = d;
    }
    tm.tm_hour = h; tm.tm_min = m; tm.tm_sec = 0; tm.tm_isdst = -1;
    struct tm want = tm;
    time_t r = mktime(&tm);
    if (r <= now) {
        tm = want;
        if (dated) tm.tm_year++; else tm.tm_mday++;
        r = mktime(&tm);
    }
    return r;
}
String dueText(time_t due) {
    if (!due) return "";
    struct tm tm;
    localtime_r(&due, &tm);
    char b[24];
    if (cfg.h12) snprintf(b, sizeof(b), "%02d-%02d %d:%02d%s", tm.tm_mon + 1, tm.tm_mday, (tm.tm_hour + 11) % 12 + 1, tm.tm_min, tm.tm_hour < 12 ? "am" : "pm");
    else strftime(b, sizeof(b), "%m-%d %H:%M", &tm);
    return b;
}

struct Todo : App {
    std::vector<T> items;
    ListView list;
    Confirm confirm;
    int editing = -1;
    const char* title() override { return "To-do"; }
    void enter() override { items = loadTodos(); list.setCount(items.size()); }
    void store() {
        String s;
        for (auto& t : items) s += String(t.done ? "1|" : "0|") + t.text + "|" + String((long long)t.due) + "\n";
        writeFile("/bree/todo.txt", s);
        list.setCount(items.size());
    }
    static void save(const String& text);
    static void saveDue(const String& text);
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e)) return;
        int i = list.sel;
        bool ch = e.k == K::Char;
        if (ch && e.c == 'n') {
            if (!sdReady()) toast("No microSD card");
            else if (items.size() >= 100) toast("List is full");
            else { if (items.empty()) enter(); editing = -1; editor.open("New task", "", save, false, 80); }
        } else if (items.empty()) return;
        else if (e.k == K::Enter || (ch && e.c == ' ')) { items[i].done = !items[i].done; store(); }
        else if (ch && e.c == 'e') { editing = i; editor.open("Edit task", items[i].text, save, false, 80); }
        else if (ch && e.c == 'd') {
            if (!net::timeValid()) toast("Sync the clock first");
            else { editing = i; editor.open("Due time", dueText(items[i].due), saveDue, false, 14); toast(cfg.h12 ? "9:00pm or MM-DD 9:00pm" : "HH:MM or MM-DD HH:MM"); }
        }
        else if (e.k == K::Del && confirm.ask(i)) { items.erase(items.begin() + i); store(); }
    }
    void update(float dt) override {
        list.update(dt);
        for (auto& t : items) { float w = t.done ? 1 : 0; t.anim += (w - t.anim) * (1 - expf(-dt * 14)); }
    }
    String label(int i) { return items[i].due ? dueText(items[i].due).substring(items[i].due - time(nullptr) < 86400 ? 6 : 0) + " " + items[i].text : items[i].text; }
    void draw(int ox) override {
        if (items.empty()) { emptyHint(ox, "n = new task"); return; }
        list.draw(ox, [this](int i) { return label(i); }, [this](int i, int x, int y) {
            uint16_t c = i == list.sel ? C_BG : C_TEXT;
            float a = items[i].anim;
            gfx.drawRoundRect(x, y + 3, 12, 12, 3, c);
            if (a > 0.05f) gfx.fillRoundRect(x + 6 - (int)(4 * a), y + 9 - (int)(4 * a), (int)(8 * a), (int)(8 * a), 2, c);
            if (a > 0.05f) gfx.drawFastHLine(x + 18, y + 9, (int)(a * std::min<int>(gfx.textWidth(label(i)), SW - 46)), c);
            return 18;
        });
    }
} todo;
void Todo::save(const String& text) {
    String s = clean(text); s.trim();
    if (!s.length()) return;
    if (todo.editing < 0) { todo.items.push_back({false, s, 0, 0}); todo.list.setCount(todo.items.size()); todo.list.sel = todo.items.size() - 1; todo.editing = todo.list.sel; }
    else todo.items[todo.editing].text = s;
    todo.store();
}
void Todo::saveDue(const String& text) {
    String s = text; s.trim();
    time_t due = s.length() ? parseDue(s, time(nullptr)) : 0;
    if (s.length() && !due) { toast("Couldn't read that time"); return; }
    todo.items[todo.editing].due = due;
    todo.store();
}

// ---------------- reminders ----------------
String reminder;
float reminderIn = 0;

// ---------------- contacts ----------------
struct Contact { String f[4]; };          // name, phone, email, note
const char* FIELD[4] = {"Name", "Phone", "Email", "Note"};

struct Card : App {                       // detail view and field editor
    Contact c;
    int sel = 0;
    float hy = 0, in = 0;
    const char* title() override { return "Contact"; }
    void enter() override { sel = 0; hy = 0; in = 0; }
    void key(const Ev& e) override;
    static void save(const String& text);
    void update(float dt) override { hy = approach(hy, sel * 26, dt, 20); in = approach(in * 100, 100, dt, 10) / 100; }
    void draw(int ox) override {
        gfx.fillSmoothRoundRect(ox + 4, 22 + (int)hy, SW - 8, 25, 6, C_CARD);
        for (int i = 0; i < 4; i++) {
            int x = ox + 10 + (int)((1 - in) * (30 + i * 30));   // staggered fly-in
            gfx.setFont(&fonts::Font0); gfx.setTextColor(accentColor());
            gfx.drawString(FIELD[i], x, 24 + i * 26);
            gfx.setFont(&fonts::Font2); gfx.setTextColor(c.f[i].length() ? C_TEXT : C_DIM);
            gfx.drawString(fitText(c.f[i].length() ? c.f[i] : String("-"), SW - 24), x, 32 + i * 26);
        }
    }
} card;

struct Contacts : App {
    std::vector<Contact> all;
    ListView list;
    Confirm confirm;
    int open_ = -1;                        // index being viewed, -1 = new
    const char* title() override { return "Contacts"; }
    void sortAll() {
        std::sort(all.begin(), all.end(), [](const Contact& a, const Contact& b) { return strcasecmp(a.f[0].c_str(), b.f[0].c_str()) < 0; });
    }
    void enter() override {
        all.clear();
        for (auto& l : splitLines(readFile("/bree/contacts.txt"))) {
            Contact c; int a = 0;
            for (int i = 0; i < 4; i++) {
                int b = l.indexOf('|', a);
                if (b < 0) b = l.length();
                if (a <= (int)l.length()) c.f[i] = l.substring(a, b);
                a = b + 1;
            }
            all.push_back(c);
        }
        sortAll();
        list.setCount(all.size());
    }
    void store() {
        String s;
        for (auto& c : all) s += c.f[0] + "|" + c.f[1] + "|" + c.f[2] + "|" + c.f[3] + "\n";
        writeFile("/bree/contacts.txt", s);
        list.setCount(all.size());
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e)) return;
        if (e.k == K::Char && e.c == 'n') {
            if (!sdReady()) toast("No microSD card");
            else if (all.size() >= 100) toast("Contact list is full");
            else { if (all.empty()) enter(); open_ = -1; card.c = Contact(); openApp(&card); }
        } else if (all.empty()) return;
        else if (e.k == K::Enter) { open_ = list.sel; card.c = all[open_]; openApp(&card); }
        else if (e.k == K::Del && confirm.ask(list.sel)) { all.erase(all.begin() + list.sel); store(); }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (all.empty()) { emptyHint(ox, "n = new contact"); return; }
        list.draw(ox, [this](int i) { return all[i].f[0]; });
    }
} contacts;

void Card::key(const Ev& e) {
    if (e.k == K::Back) closeApp();
    else if (e.k == K::Up) sel = (sel + 3) % 4;
    else if (e.k == K::Down || e.k == K::Tab) sel = (sel + 1) % 4;
    else if (e.k == K::Enter) editor.open(FIELD[sel], c.f[sel], save, false, 60);
}
void Card::save(const String& text) {
    String s = clean(text); s.trim();
    card.c.f[card.sel] = s;
    Contact& c = card.c;
    if (!c.f[0].length()) { toast("Add a name to save"); return; }
    if (contacts.open_ < 0) contacts.all.push_back(c); else contacts.all[contacts.open_] = c;
    contacts.sortAll();
    for (size_t i = 0; i < contacts.all.size(); i++)
        if (contacts.all[i].f[0] == c.f[0] && contacts.all[i].f[1] == c.f[1]) contacts.open_ = i;
    contacts.list.sel = contacts.open_;
    contacts.store();
}

// ---------------- settings ----------------
struct SettingsApp : App {
    ListView list;
    uint32_t asideAt = 0;
    const char* title() override { return "Settings"; }
    void enter() override { list.setCount(18); }
    static void savePass(const String& s) { net::setPass(s); }
    static void saveCity(const String& s) { weather::setCity(s); net::requestSync(true); }
    void leave() override { cfg.save(); }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (list.key(e)) return;
        if (e.k == K::Enter) {
            if (list.sel == 12) { editor.open("City (or City, State)", weather::city(), saveCity, false, 40); return; }
            if (list.sel == 5) { lock::change(); return; }
            if (list.sel == 16) {
                if (!sdReady()) toast("No microSD card");
                else if (!asideAt || millis() - asideAt > 2500) { asideAt = millis(); toast("Press enter again to confirm"); }
                else { asideAt = 0; int n = vault::setAside(SD); toast(n ? String(n) + " file(s) set aside" : String("No locked files found")); }
                return;
            }
            if (list.sel == 6) { openApp(wifiApp()); return; }
            if (list.sel == 17) { openApp(resetApp()); return; }
            if (list.sel == 7) { editor.open("Wi-Fi password", "", savePass, false, 63); return; }
            if (list.sel == 9) { net::requestSync(true); if (net::syncing()) toast("Syncing..."); return; }
        }
        int d = e.k == K::Left ? -1 : (e.k == K::Right || e.k == K::Enter) ? 1 : 0;
        if (!d) return;
        switch (list.sel) {
            case 0: cfg.brightness = constrain(cfg.brightness + d * 16, 8, 255); M5Cardputer.Display.setBrightness(cfg.brightness); break;
            case 1: cfg.volume = constrain(cfg.volume + d * 16, 0, 255); M5Cardputer.Speaker.setVolume(cfg.volume); break;
            case 2: cfg.accent = (cfg.accent + d + ACCENTS) % ACCENTS; break;
            case 3: cfg.sleepIdx = (cfg.sleepIdx + d + 5) % 5; break;
            case 4: cfg.hiberIdx = (cfg.hiberIdx + d + 4) % 4; break;
            case 8: net::cycleZone(d); break;
            case 10: cfg.shake = !cfg.shake; break;
            case 11: cfg.h12 = !cfg.h12; break;
            case 13: cfg.fahrenheit = !cfg.fahrenheit; break;
            case 14: cfg.theme = (cfg.theme + d + THEMES) % THEMES; applyTheme(); break;
            case 15: cfg.lockStyle = (cfg.lockStyle + d + LOCK_STYLES) % LOCK_STYLES; break;
        }
    }
    void update(float dt) override { list.update(dt); }
    String row(int i) {
        static const char* SL[] = {"30 sec", "1 min", "2 min", "5 min", "never"};
        static const char* HB[] = {"off", "5 min", "15 min", "1 hour"};
        switch (i) {
            case 0: return "Brightness   < " + String(cfg.brightness * 100 / 255) + "% >";
            case 1: return "Volume   < " + String(cfg.volume * 100 / 255) + "% >";
            case 2: return "Accent   < " + String(ACCENT_NAMES[cfg.accent]) + " >";
            case 3: return "Sleep after   < " + String(SL[cfg.sleepIdx]) + " >";
            case 4: return "Hibernate after   < " + String(HB[cfg.hiberIdx]) + " >";
            case 5: return String("Password: ") + (lock::hasPassword() ? "on" : "off");
            case 6: return "Wi-Fi: " + (net::ssid().length() ? net::ssid() : String("not set"));
            case 7: return "Wi-Fi password";
            case 8: return "Time zone   < " + String(net::zoneName()) + " >";
            case 9: return String("Sync now   ") + net::clockText() + " " + net::ampm();
            case 11: return String("Clock   < ") + (cfg.h12 ? "12-hour" : "24-hour") + " >";
            case 12: return "City: " + (weather::city().length() ? weather::city() : String("not set"));
            case 13: return String("Temperature   < ") + (cfg.fahrenheit ? "F" : "C") + " >";
            case 10: return String("Shake to skip   < ") + (cfg.shake ? "on" : "off") + " >";
            case 14: return String("Theme   < ") + THEME_NAMES[cfg.theme] + " >";
            case 15: { static const char* LS[] = {"classic", "ring", "stacked"}; return String("Lock screen   < ") + LS[cfg.lockStyle] + " >"; }
            case 16: return "Set aside locked files";
            case 17: return "Reset device...";
            default: return "";
        }
    }
    void draw(int ox) override { list.draw(ox, [this](int i) { return row(i); }); }
} settings;
// ---------------- calendar ----------------
struct Calendar : App {
    struct Ev_ { int y, m, d; String text; };
    std::vector<Ev_> events;
    std::vector<T> todos;
    std::vector<String> rows;          // the open day: events then tasks
    std::vector<int> rowEvent;         // index into events, -1 for a task
    ListView list;
    Confirm confirm;
    struct tm day = {};
    bool dayView = false;
    char head[24] = "";

    const char* title() override { return head; }
    void normalize() {
        day.tm_hour = 12; day.tm_isdst = -1;
        mktime(&day);
        strftime(head, sizeof(head), dayView ? "%a %b %e" : "%B %Y", &day);
    }
    void today() {
        time_t now = time(nullptr);
        if (!net::timeValid()) now = 1798833600;      // Jan 2027 until the clock is synced
        localtime_r(&now, &day);
        normalize();
    }
    void enter() override {
        events.clear();
        for (auto& l : splitLines(readFile("/bree/events.txt"))) {
            int y, m, d;
            if (l.length() > 11 && sscanf(l.c_str(), "%d-%d-%d|", &y, &m, &d) == 3) events.push_back({y, m, d, l.substring(11)});
        }
        todos = loadTodos();
        dayView = false;
        today();
    }
    bool onDay(const Ev_& e, int y, int m, int d) { return e.y == y && e.m == m && e.d == d; }
    bool taskOn(const T& t, int y, int m, int d) {
        if (!t.due) return false;
        struct tm tm;
        localtime_r(&t.due, &tm);
        return tm.tm_year + 1900 == y && tm.tm_mon + 1 == m && tm.tm_mday == d;
    }
    void openDay() {
        int y = day.tm_year + 1900, m = day.tm_mon + 1, d = day.tm_mday;
        rows.clear(); rowEvent.clear();
        for (size_t i = 0; i < events.size(); i++) if (onDay(events[i], y, m, d)) { rows.push_back(events[i].text); rowEvent.push_back(i); }
        for (auto& t : todos) if (taskOn(t, y, m, d)) { rows.push_back(String(t.done ? "[x] " : "[ ] ") + t.text); rowEvent.push_back(-1); }
        list.setCount(rows.size());
    }
    void store() {
        String s;
        for (auto& e : events) { char b[16]; snprintf(b, sizeof(b), "%04d-%02d-%02d|", e.y, e.m, e.d); s += b + e.text + "\n"; }
        writeFile("/bree/events.txt", s);
    }
    static void add(const String& text);
    void key(const Ev& e) override {
        if (e.k == K::Char && e.c == 'n') {
            if (!sdReady()) toast("No microSD card");
            else if (events.size() >= 200) toast("Calendar is full");
            else editText("New event", "", add, 60);
            return;
        }
        if (dayView) {
            if (e.k == K::Back) { dayView = false; normalize(); }
            else if (!list.key(e) && e.k == K::Del && !rows.empty()) {
                int i = rowEvent[list.sel];
                if (i < 0) toast("Edit tasks in To-do");
                else if (confirm.ask(i)) { events.erase(events.begin() + i); store(); openDay(); }
            }
            return;
        }
        if (e.k == K::Back) { closeApp(); return; }
        if (e.k == K::Left) day.tm_mday--;
        else if (e.k == K::Right) day.tm_mday++;
        else if (e.k == K::Up) day.tm_mday -= 7;
        else if (e.k == K::Down) day.tm_mday += 7;
        else if (e.k == K::Tab) { today(); return; }
        else if (e.k == K::Enter) { dayView = true; openDay(); }
        normalize();
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (dayView) {
            if (rows.empty()) emptyHint(ox, "n = new event");
            else list.draw(ox, [this](int i) { return rows[i]; });
            return;
        }
        int y = day.tm_year + 1900, m = day.tm_mon + 1;
        struct tm first = day;
        first.tm_mday = 1; first.tm_hour = 12; first.tm_isdst = -1;
        mktime(&first);
        static const int LEN[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        int days = LEN[m - 1] + (m == 2 && (y % 4 == 0 && (y % 100 || y % 400 == 0)));
        time_t now = time(nullptr);
        struct tm td;
        localtime_r(&now, &td);
        gfx.setFont(&fonts::Font0); gfx.setTextDatum(top_center);
        for (int i = 0; i < 7; i++) {
            char wd[2] = {"SMTWTFS"[i], 0};
            gfx.setTextColor(accentColor()); gfx.drawString(wd, ox + 18 + i * 34, 19);
        }
        for (int d = 1; d <= days; d++) {
            int cell = first.tm_wday + d - 1, x = ox + 18 + (cell % 7) * 34, cy = 30 + (cell / 7) * 16;
            bool sel = d == day.tm_mday, isToday = net::timeValid() && td.tm_year + 1900 == y && td.tm_mon + 1 == m && td.tm_mday == d;
            if (sel) gfx.fillSmoothRoundRect(x - 14, cy, 28, 15, 5, accentColor());
            else if (isToday) gfx.drawRoundRect(x - 14, cy, 28, 15, 5, C_TEXT);
            gfx.setTextColor(sel ? C_BG : C_TEXT);
            gfx.drawString(String(d), x, cy + 3);
            bool ev = false, task = false;
            for (auto& e : events) ev = ev || onDay(e, y, m, d);
            for (auto& t : todos) task = task || (!t.done && taskOn(t, y, m, d));
            if (ev) gfx.fillSmoothCircle(x + 10, cy + 4, 2, 0x5EEB);
            if (task) gfx.fillSmoothCircle(x + 10, cy + 11, 2, 0xFE45);
        }
        gfx.setTextColor(C_DIM);
        gfx.drawString("enter = open  n = event  tab = today", ox + SW / 2, 126);
        gfx.setTextDatum(top_left);
    }
} calendar;
void Calendar::add(const String& text) {
    String s = clean(text); s.trim();
    if (!s.length()) return;
    calendar.events.push_back({calendar.day.tm_year + 1900, calendar.day.tm_mon + 1, calendar.day.tm_mday, s});
    calendar.store();
    if (calendar.dayView) calendar.openDay();
}
// ---------------- quick search ----------------
struct Search : App {
    enum Kind { APP, SONG, NOTE, CONTACT, TASK };
    struct Hit { Kind kind; int index; String label, text; };
    std::vector<Hit> all, found;
    ListView list;
    String query;
    const char* title() override { return "Search"; }
    bool textMode() override { return true; }
    void add(Kind k, int i, const String& label, String text) {
        text.toLowerCase();
        all.push_back({k, i, label, text});
    }
    void build() {
        all.clear();
        for (int i = 0; appName(i); i++) add(APP, i, appName(i), appName(i));
        contacts.enter();
        for (size_t i = 0; i < contacts.all.size(); i++) {
            const Contact& c = contacts.all[i];
            add(CONTACT, i, c.f[0], c.f[0] + " " + c.f[1] + " " + c.f[2] + " " + c.f[3]);
        }
        todo.enter();
        for (size_t i = 0; i < todo.items.size(); i++) add(TASK, i, todo.items[i].text, todo.items[i].text);
        notes.enter();
        for (size_t i = 0; i < notes.items.size(); i++)      // first 400 characters, to save memory
            add(NOTE, i, notes.items[i].title, readFile(notes.items[i].path).substring(0, 400));
        std::vector<String> songs;
        musicLibrary(songs);
        for (size_t i = 0; i < songs.size(); i++) {
            String n = songs[i].substring(songs[i].lastIndexOf('/') + 1);
            int dot = n.lastIndexOf('.');
            if (dot > 0) n.remove(dot);
            all.push_back({SONG, (int)i, n, songs[i]});          // keep the real path for playing
        }
    }
    void filter() {
        found.clear();
        String q = query;
        q.toLowerCase();
        for (auto& h : all) {
            if (!q.length() || found.size() >= 50) break;
            String hay = h.kind == SONG ? h.label : h.text;
            hay.toLowerCase();
            if (hay.indexOf(q) >= 0) found.push_back(h);
        }
        list.sel = 0; list.scroll = 0; list.hy = 0;
        list.setCount(found.size());
    }
    void leave() override { all = std::vector<Hit>(); found = std::vector<Hit>(); }
    void open(const Hit& h) {
        switch (h.kind) {
            case APP: openApp(appAt(h.index)); break;
            case SONG: musicPlayFile(h.text); break;
            case CONTACT: contacts.open_ = h.index; card.c = contacts.all[h.index]; openApp(&card); break;
            case TASK: openApp(&todo); todo.list.sel = h.index; break;
            case NOTE: {
                String path = notes.items[h.index].path, body = readFile(path);
                if (body.length() > Editor::MAXLEN) { toast("Too big to edit here"); return; }
                notes.editing = path;
                editor.open("Edit note", body, Notes::save);
            } break;
        }
    }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (e.k == K::Up || (e.k == K::Char && e.c == ';')) list.key({K::Up});
        else if (e.k == K::Down || (e.k == K::Char && e.c == '.')) list.key({K::Down});
        else if (e.k == K::Enter) { if (!found.empty()) { Hit h = found[list.sel]; open(h); } }
        else if (e.k == K::Del) { if (query.length()) query.remove(query.length() - 1); filter(); }
        else if (e.k == K::Char && query.length() < 24) { query += e.c; filter(); }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        gfx.setFont(&fonts::Font2);
        if (found.empty()) {
            gfx.setTextColor(accentColor()); gfx.drawString(query + "_", ox + 10, 24);
            gfx.setTextColor(C_DIM); gfx.drawString(query.length() ? "No matches" : "Type to search", ox + 10, 50);
            return;
        }
        static const char* TAG[] = {"app", "song", "note", "who", "to-do"};
        list.draw(ox, [this](int i) { return found[i].label; }, [this](int i, int x, int y) {
            gfx.setTextColor(i == list.sel ? C_BG : accentColor());
            gfx.drawString(TAG[found[i].kind], x, y + 1);
            gfx.setTextColor(i == list.sel ? C_BG : C_TEXT);
            return 40;
        });
        gfx.fillRect(ox, SH - 16, SW, 16, C_CARD);
        gfx.setTextColor(C_TEXT); gfx.drawString("search: " + query + "_", ox + 8, SH - 16);
    }
} search;
}  // namespace

void startSearch(char first) {
    search.query = String(first);
    search.build();
    search.filter();
    openApp(&search);
}

void editText(const char* title, const String& initial, void (*save)(const String&), int max) {
    editor.open(title, initial, save, false, max);
}
App* calendarApp() { return &calendar; }

// Tasks that came due since the last alert. Runs while unlocked, never wakes the device.
void checkReminders() {
    static uint32_t last = 0;
    if (reminder.length() || !net::timeValid() || (last && millis() - last < 15000)) return;
    last = millis();
    if (!sdReady()) return;
    time_t now = time(nullptr);
    Preferences p;
    p.begin("remind", true);
    time_t seen = p.getLong64("seen", 0);
    p.end();
    int n = 0;
    for (auto& t : loadTodos())
        if (!t.done && t.due > seen && t.due <= now) { if (!n++) reminder = t.text; }
    if (!n) return;
    if (n > 1) reminder += " (+" + String(n - 1) + " more)";
    p.begin("remind", false);
    p.putLong64("seen", now);
    p.end();
    reminderIn = 0;
    if (!audio::playing()) M5Cardputer.Speaker.tone(1760, 250);
}
bool drawReminder() {
    if (!reminder.length()) return false;
    reminderIn += (1 - reminderIn) * 0.25f;
    int y = SH - (int)(reminderIn * 100);
    gfx.fillSmoothRoundRect(8, y, SW - 16, 86, 12, accentColor());
    gfx.setTextColor(C_BG);
    gfx.setFont(&fonts::Font4); gfx.drawString("Reminder", 20, y + 8);
    gfx.setFont(&fonts::Font2); gfx.drawString(fitText(reminder, SW - 40), 20, y + 40);
    gfx.drawString("any key to dismiss", 20, y + 64);
    return true;
}
bool dismissReminder() {
    if (!reminder.length()) return false;
    reminder = "";
    return true;
}

App* notesApp() { return &notes; }
App* todoApp() { return &todo; }
App* contactsApp() { return &contacts; }
App* settingsApp() { return &settings; }
