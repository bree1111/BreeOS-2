#include "weather.h"
#include "extras.h"
#include <HTTPClient.h>
#include <ArduinoJson.h>

namespace {
struct Data { float now, hi[3], lo[3]; int16_t code, codes[3]; char place[40]; int64_t at; };
Data data = {};
volatile bool running = false, abortFetch = false, failed = false;

String encode(const String& s) {
    String o;
    for (char c : s) {
        if (isalnum((uint8_t)c)) o += c;
        else { char b[4]; snprintf(b, sizeof(b), "%%%02X", (uint8_t)c); o += b; }
    }
    return o;
}
bool getJson(const String& url, JsonDocument& doc) {
    if (abortFetch) return false;
    HTTPClient http;
    http.setConnectTimeout(3000);
    http.setTimeout(4000);
    if (!http.begin(url)) return false;
    bool ok = http.GET() == 200 && !deserializeJson(doc, http.getString());
    http.end();
    return ok;
}
// "City" or "City, Region"
bool fetchInto(Data& d) {
    String name = weather::city(), region;
    int comma = name.indexOf(',');
    if (comma >= 0) { region = name.substring(comma + 1); name = name.substring(0, comma); }
    name.trim(); region.trim();
    JsonDocument geo;
    if (!getJson("http://geocoding-api.open-meteo.com/v1/search?count=10&name=" + encode(name), geo)) return false;
    JsonObject hit;
    for (JsonObject r : geo["results"].as<JsonArray>()) {
        if (!region.length() || region.equalsIgnoreCase(r["admin1"] | "") || region.equalsIgnoreCase(r["country"] | "") ||
            region.equalsIgnoreCase(r["country_code"] | "")) { hit = r; break; }
    }
    if (hit.isNull()) return false;
    char url[260];
    snprintf(url, sizeof(url), "http://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f"
             "&current=temperature_2m,weather_code&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=3&timezone=auto",
             hit["latitude"].as<float>(), hit["longitude"].as<float>());
    JsonDocument fc;
    if (!getJson(url, fc) || fc["current"]["temperature_2m"].isNull()) return false;
    d.now = fc["current"]["temperature_2m"];
    d.code = fc["current"]["weather_code"];
    for (int i = 0; i < 3; i++) {
        d.hi[i] = fc["daily"]["temperature_2m_max"][i];
        d.lo[i] = fc["daily"]["temperature_2m_min"][i];
        d.codes[i] = fc["daily"]["weather_code"][i];
    }
    snprintf(d.place, sizeof(d.place), "%s, %s", hit["name"] | "?", hit["admin1"] | (hit["country"] | ""));
    d.at = time(nullptr);
    return true;
}
void task(void*) {
    {
        Data d = {};
        failed = false;
        if (fetchInto(d)) {
            data = d;
            Preferences p; p.begin("wx", false); p.putBytes("d", &d, sizeof(d)); p.end();
        } else failed = !abortFetch;     // no UI calls from this core
    }
    running = false;
    vTaskDelete(nullptr);
}
int deg(float c) { return (int)lroundf(cfg.fahrenheit ? c * 9 / 5 + 32 : c); }
const char* describe(int c) {
    if (c == 0) return "Clear";
    if (c <= 2) return "Partly cloudy";
    if (c == 3) return "Cloudy";
    if (c <= 48) return "Fog";
    if (c <= 57) return "Drizzle";
    if (c <= 67) return "Rain";
    if (c <= 77) return "Snow";
    if (c <= 82) return "Showers";
    if (c <= 86) return "Snow";
    return "Storm";
}
// number followed by a hand-drawn degree sign; returns the width used
int temp(int x, int y, float c) {
    String s = String(deg(c));
    gfx.drawString(s, x, y);
    int w = gfx.textWidth(s);
    gfx.drawCircle(x + w + 3, y + 3, 2, gfx.getTextStyle().fore_rgb888);
    return w + 8;
}

struct Weather : App {
    float t = 0;
    const char* title() override { return "Weather"; }
    void enter() override { t = 0; if (weather::stale()) net::requestSync(true); }
    void key(const Ev& e) override {
        if (e.k == K::Back) closeApp();
        else if (e.k == K::Enter || (e.k == K::Char && e.c == 'r')) net::requestSync(true);
    }
    void update(float dt) override { t += dt; }
    void draw(int ox) override {
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
        if (!weather::current()) {
            gfx.drawString(!weather::city().length() ? "Set your City in Settings" : weather::fetching() || net::syncing() ? "Fetching..." : failed ? "No weather. Check City, then r" : "r = refresh", ox + 10, 60);
            return;
        }
        gfx.drawString(fitText(data.place, SW - 20), ox + 10, 18);
        weather::icon(ox + 30, 52 + (int)(2 * sinf(t * 2)), 16, data.code, C_BG);
        gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT);
        temp(ox + 62, 40, data.now);
        gfx.setFont(&fonts::Font2); gfx.setTextColor(accentColor());
        gfx.drawString(describe(data.code), ox + 120, 44);
        static const char* DAY[] = {"Today", "Tomorrow", "Day after"};
        for (int i = 0; i < 3; i++) {
            int y = 74 + i * 20;
            gfx.setTextColor(C_DIM); gfx.drawString(DAY[i], ox + 10, y);
            weather::icon(ox + 104, y + 8, 6, data.codes[i], C_BG);
            gfx.setTextColor(C_TEXT); temp(ox + 140, y, data.hi[i]);
            gfx.setTextColor(C_DIM); temp(ox + 190, y, data.lo[i]);
        }
    }
} app;
}  // namespace

namespace weather {
void stopFetch();
void begin() {
    Preferences p; p.begin("wx", true);
    if (p.getBytesLength("d") == sizeof(data)) p.getBytes("d", &data, sizeof(data));
    p.end();
    data.place[sizeof(data.place) - 1] = 0;
}
String city() { Preferences p; p.begin("net", true); String s = p.getString("city", ""); p.end(); return s; }
void setCity(const String& s) {
    stopFetch();
    Preferences p; p.begin("net", false); p.putString("city", s); p.end();
    data = {};
    p.begin("wx", false); p.clear(); p.end();
}
bool current() { return data.at && net::timeValid() && time(nullptr) - data.at < 6 * 3600; }
bool stale() { return city().length() && (!current() || time(nullptr) - data.at > 1800); }
bool fetching() { return running; }
void startFetch() {
    if (running) return;
    abortFetch = false;
    running = true;
    if (xTaskCreatePinnedToCore(task, "weather", 8192, nullptr, 1, nullptr, 0) != pdPASS) running = false;
}
void stopFetch() { abortFetch = true; while (running) delay(20); }
const char* place() { return data.place; }
void icon(int cx, int cy, int r, int code, uint16_t bg) {
    auto cloud = [&](int x, int y, uint16_t c) {
        gfx.fillSmoothCircle(x - r / 2, y + r / 5, r / 2, c);
        gfx.fillSmoothCircle(x + r / 8, y - r / 8, r * 2 / 3, c);
        gfx.fillSmoothCircle(x + r * 2 / 3, y + r / 4, r * 2 / 5, c);
        gfx.fillRect(x - r / 2, y + r / 4, r + r / 6, r * 2 / 5 + 1, c);
    };
    if (code <= 2) {
        int sx = code ? cx + r / 3 : cx, sy = code ? cy - r / 3 : cy;
        gfx.fillSmoothCircle(sx, sy, r * 3 / 5, 0xFDC0);
        if (code) cloud(cx - r / 6, cy + r / 4, C_TEXT);
        return;
    }
    cloud(cx, cy - r / 4, C_DIM);
    bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    if (code >= 95) gfx.fillTriangle(cx - r / 4, cy + r / 4, cx + r / 3, cy + r / 4, cx - r / 6, cy + r, 0xFDC0);
    else if (code >= 51) for (int i = -1; i <= 1; i++) {
        if (snow) gfx.fillSmoothCircle(cx + i * r / 2, cy + r * 3 / 4, std::max(1, r / 8), C_TEXT);
        else gfx.drawLine(cx + i * r / 2, cy + r / 2, cx + i * r / 2 - r / 6, cy + r, 0x4F3F);
    }
}
void statusLine() {
    gfx.setFont(&fonts::Font2);
    if (!current()) return;
    icon(12, 8, 7, data.code, C_BG);
    gfx.setTextColor(C_TEXT);
    int w = temp(26, 0, data.now);
    gfx.drawString(describe(data.code), 30 + w, 0);
}
}  // namespace weather
App* weatherApp() { return &app; }
