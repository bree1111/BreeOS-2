#include "core.h"
#include "audio.h"
#include "calc.h"

namespace {
String number(double v) {
    char b[32];
    snprintf(b, sizeof(b), "%.10g", v);
    return b;
}
// ---------------- calculator and unit converter ----------------
struct Unit { const char* name; double scale, offset; };     // base = value * scale + offset
const Unit LENGTH[] = {{"m", 1, 0}, {"km", 1000, 0}, {"cm", 0.01, 0}, {"mi", 1609.344, 0}, {"ft", 0.3048, 0}, {"in", 0.0254, 0}};
const Unit WEIGHT[] = {{"kg", 1, 0}, {"g", 0.001, 0}, {"lb", 0.45359237, 0}, {"oz", 0.028349523125, 0}};
const Unit TEMP[] = {{"C", 1, 0}, {"F", 5.0 / 9, -160.0 / 9}, {"K", 1, -273.15}};
const Unit VOLUME[] = {{"L", 1, 0}, {"mL", 0.001, 0}, {"gal", 3.785411784, 0}, {"cup", 0.2365882365, 0}, {"fl oz", 0.0295735295625, 0}};
const Unit SPEED[] = {{"km/h", 1, 0}, {"mph", 1.609344, 0}, {"m/s", 3.6, 0}, {"knot", 1.852, 0}};
struct Group { const char* name; const Unit* u; int n; };
const Group GROUPS[] = {{"Length", LENGTH, 6}, {"Weight", WEIGHT, 4}, {"Temperature", TEMP, 3}, {"Volume", VOLUME, 5}, {"Speed", SPEED, 4}};

struct Calculator : App {
    String expr, result, last, value = "1";
    bool convert = false;
    int group = 0, unit = 0;
    float pop = 1;
    const char* title() override { return convert ? "Convert" : "Calculator"; }
    bool textMode() override { return true; }
    void key(const Ev& e) override {
        if (e.k == K::Back) { closeApp(); return; }
        if (e.k == K::Tab) { convert = !convert; return; }
        if (convert) {
            if (e.k == K::Del) { if (value.length()) value.remove(value.length() - 1); }
            else if (e.k == K::Char && (isdigit(e.c) || e.c == '.' || (e.c == '-' && !value.length())) && value.length() < 14) value += e.c;
            else if (e.k == K::Char && e.c == 'c') { group = (group + 1) % 5; unit = 0; }
            else if (e.k == K::Char && e.c == 'u') unit = (unit + 1) % GROUPS[group].n;
            return;
        }
        if (e.k == K::Del) { if (expr.length()) expr.remove(expr.length() - 1); result = ""; }
        else if (e.k == K::Enter) {
            double v;
            if (!expr.length()) return;
            if (calc::eval(expr.c_str(), v)) { result = number(v); last = expr + " = " + result; }
            else result = "error";
            pop = 0;
        } else if (e.k == K::Char && strchr("0123456789.+-*/x%^() ", e.c)) {
            if (result.length() && result != "error") expr = strchr("+-*/x%^", e.c) ? result : "";   // carry on or start over
            result = "";
            if (expr.length() < 40) expr += e.c;
        }
    }
    void update(float dt) override { pop = std::min(1.f, pop + dt * 5); }
    void draw(int ox) override {
        gfx.setTextDatum(top_right);
        if (!convert) {
            gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
            gfx.drawString(fitText(last, SW - 16), ox + SW - 8, 22);
            gfx.setTextColor(C_TEXT);
            String tail = expr;
            while (gfx.textWidth(tail) > SW - 16) tail.remove(0, 1);
            gfx.drawString(tail + "_", ox + SW - 8, 48);
            gfx.setFont(&fonts::Font4); gfx.setTextColor(accentColor());
            gfx.drawString(result, ox + SW - 8, 72 + (int)((1 - pop) * 14));
        } else {
            const Group& g = GROUPS[group];
            gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT);
            gfx.drawString(value + "_ " + g.u[unit].name, ox + SW - 8, 20);
            double v = atof(value.c_str()), base = v * g.u[unit].scale + g.u[unit].offset;
            gfx.setFont(&fonts::Font2);
            int row = 0;
            for (int i = 0; i < g.n; i++) {
                if (i == unit) continue;
                gfx.setTextColor(accentColor());
                gfx.drawString(number((base - g.u[i].offset) / g.u[i].scale) + " " + g.u[i].name, ox + SW - 8, 48 + row++ * 14);
            }
        }
        gfx.setTextDatum(top_left);
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
        gfx.drawString(convert ? "c type  u unit  tab calc" : "tab = converter", ox + 6, 119);
    }
} calculator;

// ---------------- SD card file manager ----------------
struct Files : App {
    struct Item { String name; bool dir; uint32_t size; };
    std::vector<Item> items;
    ListView list;
    Confirm confirm;
    String dir = "/", target;
    const char* title() override { return dir == "/" ? "Files" : dir.c_str() + dir.lastIndexOf('/') + 1; }
    String full(const String& name) { return dir == "/" ? "/" + name : dir + "/" + name; }
    bool locked(const String& path) { return path == "/bree" || path.startsWith("/bree/"); }   // the apps' own data
    static String sizeText(uint32_t b) {
        if (b >= 1048576) return String(b / 1048576.0f, 1) + "M";
        if (b >= 1024) return String(b / 1024) + "K";
        return String(b) + "B";
    }
    void refresh() {
        items.clear();
        if (sdReady()) {
            File d = SD.open(dir);
            if (d) for (File f = d.openNextFile(); f && items.size() < 150; f = d.openNextFile()) {
                String n = f.name();
                n = n.substring(n.lastIndexOf('/') + 1);
                items.push_back({n, f.isDirectory(), (uint32_t)f.size()});
                f.close();
            }
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            return a.dir != b.dir ? a.dir : strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        list.setCount(items.size());
    }
    void enter() override { dir = "/"; list.sel = 0; list.scroll = 0; list.hy = 0; refresh(); }
    static void rename(const String& name);
    void key(const Ev& e) override {
        if (e.k == K::Back) {
            if (dir == "/") { closeApp(); return; }
            int cut = dir.lastIndexOf('/');
            dir = cut ? dir.substring(0, cut) : String("/");
            list.sel = 0; refresh();
            return;
        }
        if (list.key(e) || items.empty()) return;
        const Item it = items[list.sel];
        String path = full(it.name);
        if (e.k == K::Enter) {
            if (it.dir) { dir = path; list.sel = 0; list.scroll = 0; list.hy = 0; refresh(); }
            else if (audio::supported(it.name)) { musicRelease(); if (!audio::play(path)) toast("Can't play that"); }
            else toast(sizeText(it.size) + "  " + it.name);
        } else if (e.k == K::Del) {
            if (locked(path)) toast("Use Notes / To-do for these");
            else if (confirm.ask(list.sel)) {
                audio::stop();
                if (!(it.dir ? SD.rmdir(path) : SD.remove(path))) toast(it.dir ? "Folder isn't empty" : "Couldn't delete");
                refresh();
            }
        } else if (e.k == K::Char && e.c == 'r') {
            if (locked(path)) toast("Use Notes / To-do for these");
            else { target = path; editText("Rename", it.name, rename, 60); }
        }
    }
    void update(float dt) override { list.update(dt); }
    void draw(int ox) override {
        if (items.empty()) {
            gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
            gfx.drawString(sdReady() ? "Empty folder" : "No microSD card", ox + 10, 60);
            return;
        }
        list.draw(ox, [this](int i) { return items[i].dir ? items[i].name + "/" : items[i].name + "  " + sizeText(items[i].size); });
    }
} files;
void Files::rename(const String& name) {
    String n = name;
    n.trim();
    for (char c : String("\\/\"*:<>?|")) n.replace(String(c), "_");
    if (!n.length() || n == "." || n == "..") return;
    String to = files.full(n);
    if (files.locked(to) || SD.exists(to)) { toast("That name is taken"); return; }
    audio::stop();
    if (!SD.rename(files.target, to)) toast("Couldn't rename");
    files.refresh();
}
}  // namespace

App* calculatorApp() { return &calculator; }
App* filesApp() { return &files; }
