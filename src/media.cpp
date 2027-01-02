#include "core.h"
#include "memreport.h"
#include "audio.h"
#include "art.h"
#include "extras.h"

namespace {
String baseName(const String& p) { return p.substring(p.lastIndexOf('/') + 1); }
String noExt(const String& p) { String b = baseName(p); int d = b.lastIndexOf('.'); return d > 0 ? b.substring(0, d) : b; }

void scan(const String& dir, std::vector<String>& out, int depth) {
    File d = SD.open(dir);
    if (!d || !d.isDirectory()) return;
    for (File f = d.openNextFile(); f && out.size() < 150; f = d.openNextFile()) {
        String n = baseName(f.name()), full = dir + "/" + n;
        if (f.isDirectory()) { if (depth > 0 && !n.startsWith(".")) scan(full, out, depth - 1); }
        else if (audio::supported(n)) out.push_back(full);
        f.close();
    }
}

void visualizer(int ox, int y, int h) {
    static float bar[24];
    for (int i = 0; i < 24; i++) {
        float t = audio::playing() && !audio::paused() ? audio::level(8 + i) / 31.f : 0;
        bar[i] += (t - bar[i]) * 0.35f;
        int bh = 2 + (int)(bar[i] * (h - 2));
        gfx.fillRoundRect(ox + 12 + i * 9, y - bh, 6, bh, 2, accentColor());
    }
}

// ---------------- music ----------------
const char* FAVS = "/bree/favorites.m3u";
const char* PLDIR = "/music/playlists/";

std::vector<String> readList(const String& file) {
    std::vector<String> v;
    String s = readFile(file);
    int a = 0;
    while (a < (int)s.length() && v.size() < 150) {
        int b = s.indexOf('\n', a);
        if (b < 0) b = s.length();
        String l = s.substring(a, b);
        l.trim();
        if (l.length() && l[0] != '#') v.push_back(l[0] == '/' ? l : PLDIR + l);
        a = b + 1;
    }
    return v;
}
void writeList(const String& file, const std::vector<String>& v) {
    String s;
    for (auto& p : v) s += p + "\n";
    if (!writePlain(file, s)) toast("Couldn't save list");
}
void heart(int x, int y, bool full) {
    uint16_t c = full ? 0xFB56 : C_DIM;
    gfx.fillSmoothCircle(x - 3, y, 4, c);
    gfx.fillSmoothCircle(x + 3, y, 4, c);
    gfx.fillTriangle(x - 7, y + 1, x + 7, y + 1, x, y + 9, c);
    if (!full) { gfx.fillSmoothCircle(x - 3, y, 2, C_BG); gfx.fillSmoothCircle(x + 3, y, 2, C_BG); gfx.fillTriangle(x - 4, y + 1, x + 4, y + 1, x, y + 6, C_BG); }
}

struct Music : App {
    enum View { MENU, SONGS, LISTS, PICK };
    View view = MENU, back = MENU;
    int backSel = 0;
    bool pickFromPlayer = false;
    std::vector<String> tracks, favs, shown, queue, lists;
    ListView list;
    Confirm confirm;
    String listFile, listName, adding, resumePath;
    uint32_t resumeByte = 0, resumeSec = 0, savedAt = 0;
    bool now = false, shuffle = false, repeat = false, mine = false;
    int cur = -1;
    String problem;                  // why the last track didn't play
    bool resumed = false;            // started part-way through
    int sleepMin = 0;                // 0 = no sleep timer
    uint32_t sleepAt = 0;
    float slide = 0, spin = 0, t = 0;
    M5Canvas cover;
    String coverFor;
    bool hasCover = false;

    const char* title() override {
        if (now) return "Now playing";
        return view == SONGS ? listName.c_str() : view == LISTS ? "Playlists" : view == PICK ? "Add to playlist" : "Music";
    }
    void leave() override { cfg.save(); }
    void onSleep() override { saveResume(); }

    void loadCover(const String& track) {
        if (track == coverFor) return;
        coverFor = track;
        hasCover = (cover.getBuffer() || cover.createSprite(art::SIZE, art::SIZE)) && art::load(SD, track, cover);
    }
    bool isFav(const String& p) { return std::find(favs.begin(), favs.end(), p) != favs.end(); }
    void toggleFav(const String& p) {
        auto it = std::find(favs.begin(), favs.end(), p);
        if (it == favs.end()) { favs.push_back(p); toast("Added to favorites"); }
        else { favs.erase(it); toast("Removed from favorites"); }
        writeList(FAVS, favs);
    }
    void loadResume() {
        Preferences p; p.begin("resume", true);
        resumePath = p.getString("path", ""); resumeByte = p.getUInt("byte", 0); resumeSec = p.getUInt("sec", 0);
        p.end();
        if (resumePath.length() && (!sdReady() || !SD.exists(resumePath))) resumePath = "";
    }
    void saveResume() {
        savedAt = millis();
        if (!mine || !audio::playing() || cur < 0 || cur >= (int)queue.size()) return;
        resumePath = queue[cur]; resumeByte = audio::position(); resumeSec = audio::elapsedSec();
        Preferences p; p.begin("resume", false);
        p.putString("path", resumePath); p.putUInt("byte", resumeByte); p.putUInt("sec", resumeSec);
        p.end();
    }
    void loadPlaylists() {
        lists.clear();
        File d = SD.open("/music/playlists");
        if (d) for (File f = d.openNextFile(); f && lists.size() < 30; f = d.openNextFile()) {
            String n = baseName(f.name());
            if (n.endsWith(".m3u") && !n.startsWith(".")) lists.push_back(n.substring(0, n.length() - 4));
            f.close();
        }
        std::sort(lists.begin(), lists.end());
    }
    void go(View v) {
        view = v;
        list.sel = 0; list.scroll = 0; list.hy = 0;
        if (v == MENU) list.setCount(menu().size());
        else if (v == SONGS) list.setCount(shown.size());
        else { loadPlaylists(); list.setCount(lists.size() + 1); }
    }
    std::vector<String> menu() {
        std::vector<String> m;
        if (resumePath.length()) m.push_back("Resume: " + noExt(resumePath));
        m.push_back("All songs"); m.push_back("Favorites"); m.push_back("Playlists");
        return m;
    }
    void openSongs(const String& name, const String& file, const std::vector<String>& v) {
        listName = name; listFile = file; shown = v;
        go(SONGS);
    }
    void enter() override {
        tracks.clear();
        if (sdReady()) scan("/music", tracks, 2);
        std::sort(tracks.begin(), tracks.end());
        favs = readList(FAVS);
        loadResume();
        now = mine && audio::playing();
        slide = now ? 1 : 0;
        go(MENU);
    }
    void play(int i, uint32_t fromByte = 0, uint32_t fromSec = 0) {
        if (queue.empty()) return;
        cur = (i + (int)queue.size()) % queue.size();
        t = 0; mine = true;
        problem = "";
        resumed = fromByte > 0;
        net::stopSync();             // Wi-Fi takes memory the decoder needs
        audio::stop();               // free the card while the picture is read
        loadCover(queue[cur]);
        if (audio::play(queue[cur], fromByte, fromSec)) saveResume();
    }
    void step(int d) { play(shuffle && queue.size() > 1 ? cur + 1 + random(queue.size() - 1) : cur + d); }
    // Recorder calls this when it takes over the speaker
    void release() { saveResume(); mine = false; now = false; }

    // pause or carry on; after a stop, the same song starts from the top
    void toggle() {
        if (audio::playing()) { audio::togglePause(); saveResume(); }
        else if (mine && cur >= 0 && !queue.empty()) play(cur);
    }
    void stopSong() {
        if (!audio::playing()) return;
        saveResume();                // "Resume" in the menu still goes back to here
        audio::stop();
        problem = "";
        toast("Stopped");
    }
    void volume(int d) {
        cfg.volume = constrain(cfg.volume + d, 0, 255);
        M5Cardputer.Speaker.setVolume(cfg.volume);
        toast("Volume " + String(cfg.volume * 100 / 255) + "%");
    }
    static void newList(const String& name);
    void pickFor(const String& song) {
        adding = song; back = view; backSel = list.sel; pickFromPlayer = now; now = false;
        go(PICK);
    }
    void donePicking() {             // back to wherever "a" was pressed
        if (back == SONGS) { view = SONGS; list.setCount(shown.size()); }
        else go(back);
        list.sel = backSel; list.setCount(list.count);
        now = pickFromPlayer;
    }

    void key(const Ev& e) override {
        bool ch = e.k == K::Char;
        if (now) {
            if (e.k == K::Back) now = false;
            else if (e.k == K::Enter || (ch && e.c == ' ')) toggle();
            else if (ch && e.c == 'x') stopSong();
            else if (e.k == K::Left) step(-1);
            else if (e.k == K::Right) step(1);
            else if (e.k == K::Up) volume(16);
            else if (e.k == K::Down) volume(-16);
            else if (ch && e.c == 's') { shuffle = !shuffle; toast(shuffle ? "Shuffle on" : "Shuffle off"); }
            else if (ch && e.c == 'r') { repeat = !repeat; toast(repeat ? "Repeat one" : "Repeat off"); }
            else if (ch && e.c == 't') {
                sleepMin = sleepMin == 0 ? 15 : sleepMin == 15 ? 30 : sleepMin == 30 ? 60 : 0;
                sleepAt = millis() + sleepMin * 60000UL;
                toast(sleepMin ? "Stops in " + String(sleepMin) + " min" : String("Sleep timer off"));
            }
            else if (ch && e.c == 'f' && cur >= 0) toggleFav(queue[cur]);
            else if (ch && e.c == 'a' && cur >= 0 && sdReady()) pickFor(queue[cur]);
            return;
        }
        if (e.k == K::Back) {
            if (view == MENU) closeApp();
            else if (view == PICK) donePicking();
            else go(view == SONGS && listFile.startsWith(PLDIR) ? LISTS : MENU);
            return;
        }
        if (e.k == K::Right && mine && audio::playing()) { now = true; return; }
        if (ch && e.c == ' ') { toggle(); return; }
        if (ch && e.c == 'x') { stopSong(); return; }
        if (ch && e.c == 'n' && (view == LISTS || view == PICK)) { editText("Playlist name", "", newList, 30); return; }
        if (list.key(e)) return;
        int i = list.sel;
        if (view == MENU && e.k == K::Enter) {
            int pick = i - (resumePath.length() ? 1 : 0);
            if (pick < 0) {
                if (!mine || !audio::playing()) {
                    queue = tracks;
                    auto it = std::find(queue.begin(), queue.end(), resumePath);
                    if (it == queue.end()) it = queue.insert(queue.begin(), resumePath);
                    play(it - queue.begin(), resumeByte, resumeSec);
                }
                now = true;
            } else if (pick == 0) openSongs("All songs", "", tracks);
            else if (pick == 1) openSongs("Favorites", FAVS, favs);
            else go(LISTS);
        } else if (view == SONGS) {
            if (shown.empty()) return;
            if (e.k == K::Enter) {
                if (!mine || !audio::playing() || queue != shown || i != cur) { queue = shown; play(i); }
                now = true;
            } else if (ch && e.c == 'f') { toggleFav(shown[i]); if (listFile == FAVS) { shown = favs; list.setCount(shown.size()); } }
            else if (ch && e.c == 'a') pickFor(shown[i]);
            else if (e.k == K::Del && listFile.length() && confirm.ask(i)) {
                shown.erase(shown.begin() + i);
                writeList(listFile, shown);
                if (listFile == FAVS) favs = shown;
                list.setCount(shown.size());
            }
        } else if (view == LISTS || view == PICK) {
            if (e.k == K::Enter && i == 0) editText("Playlist name", "", newList, 30);
            else if (i == 0) return;
            else if (e.k == K::Enter) {
                String file = PLDIR + lists[i - 1] + ".m3u";
                std::vector<String> v = readList(file);
                if (view == PICK) {
                    if (std::find(v.begin(), v.end(), adding) == v.end()) { v.push_back(adding); writeList(file, v); }
                    toast("Added to " + lists[i - 1]);
                    donePicking();
                } else openSongs(lists[i - 1], file, v);
            } else if (e.k == K::Del && view == LISTS && confirm.ask(i)) { SD.remove(PLDIR + lists[i - 1] + ".m3u"); go(LISTS); }
        }
    }
    void update(float dt) override {
        // also called with dt = 0 while another screen is showing
        if (mine) {
            if (audio::takeFinished()) { if (repeat) play(cur); else step(1); }
            else if (audio::takeError() && cur >= 0) {     // stop here; never skip through the library
              if (resumed) play(cur);                      // resume point didn't work: start the song over
              else {
                problem = audio::why();
                mem::write(SD);                           // /memory.txt for troubleshooting
                toast(problem);
              }
            }
            if (sleepMin && (int32_t)(millis() - sleepAt) >= 0) {
                sleepMin = 0;
                if (audio::playing() && !audio::paused()) { audio::togglePause(); saveResume(); }
            }
            if (millis() - savedAt > 15000 && !audio::paused()) saveResume();
        }
        if (dt <= 0) return;
        t += dt;
        if (audio::playing() && !audio::paused()) spin += dt * 2.4f;
        list.update(dt);
        float want = now ? 1 : 0;
        slide += (want - slide) * (1 - expf(-dt * 14));
        if (fabsf(want - slide) < 0.005f) slide = want;
    }
    void draw(int ox) override {
        if (slide < 1) {
            if (view == MENU) {
                std::vector<String> m = menu();
                list.draw(ox, [&m](int i) { return m[i]; });
            } else if (view == SONGS) {
                if (shown.empty()) {
                    gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
                    gfx.drawString(listFile == FAVS ? "f on a song adds it here" : listFile.length() ? "a on a song adds it here" : "Put songs in /music", ox + 10, 60);
                } else list.draw(ox, [this](int i) {
                    return String(mine && cur >= 0 && cur < (int)queue.size() && shown[i] == queue[cur] ? "> " : "") + (isFav(shown[i]) ? "* " : "") + noExt(shown[i]);
                });
            } else list.draw(ox, [this](int i) { return i == 0 ? String("+ New playlist") : lists[i - 1]; });
        }
        if (slide > 0 && cur >= 0 && cur < (int)queue.size()) {     // player sheet rises from the bottom
            int y = (int)((1 - slide) * SH);
            gfx.fillRect(ox, y + BAR_H, SW, SH - BAR_H, C_BG);
            int cx = ox + 38, cy = y + 52;
            if (hasCover && coverFor == queue[cur]) cover.pushSprite(&gfx, cx - art::SIZE / 2, cy - art::SIZE / 2);
            else {
                gfx.fillSmoothCircle(cx, cy, 28, C_CARD);
                gfx.drawCircle(cx, cy, 21, C_DIM);
                gfx.fillSmoothCircle(cx, cy, 10, accentColor());
                gfx.fillSmoothCircle(cx + (int)(18 * cosf(spin)), cy + (int)(18 * sinf(spin)), 3, C_TEXT);
                gfx.fillSmoothCircle(cx, cy, 3, C_BG);
            }
            String name = noExt(queue[cur]);
            gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT);
            int w = gfx.textWidth(name), room = SW - 82, shift = 0;
            if (w > room) shift = (int)(std::max(0.f, t - 1.f) * 35) % (w + 40);
            gfx.setClipRect(ox + 76, y + 24, room, 28);
            gfx.drawString(name, ox + 76 - shift, y + 26);
            if (w > room) gfx.drawString(name, ox + 76 - shift + w + 40, y + 26);
            gfx.clearClipRect();
            gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
            uint32_t s = audio::elapsedSec();
            char info[48];
            snprintf(info, sizeof(info), "%u:%02u  %d/%d %s%s", (unsigned)(s / 60), (unsigned)(s % 60), cur + 1, (int)queue.size(),
                     shuffle ? "shf " : "", repeat ? "rpt" : "");
            gfx.drawString(info, ox + 76, y + 55);
            heart(ox + SW - 16, y + 64, isFav(queue[cur]));
            if (sleepMin) {
                gfx.setTextColor(accentColor());
                gfx.drawString("zz " + String((sleepAt - millis()) / 60000 + 1) + "m", ox + 150, y + 70);
            }
            visualizer(ox, y + 115, 30);
            gfx.fillRoundRect(ox + 12, y + 122, 216, 4, 2, C_CARD);
            gfx.fillRoundRect(ox + 12, y + 122, (int)(216 * audio::progress()), 4, 2, C_TEXT);
            if (problem.length()) { gfx.setTextColor(C_RED); gfx.drawString(problem, ox + 12, y + 70); }
            else if (audio::paused() || !audio::playing()) { gfx.setTextColor(accentColor()); gfx.drawString(audio::playing() ? "paused" : "stopped", ox + 76, y + 70); }
        }
    }
} music;
void Music::newList(const String& name) {
    String n;
    for (char c : name) n += strchr("\\/\"*:<>?|.", c) ? '_' : c;
    n.trim();
    if (!n.length() || !sdReady()) return;
    String file = PLDIR + n + ".m3u";
    std::vector<String> v;
    if (SD.exists(file)) v = readList(file);
    if (music.view == PICK) {
        v.push_back(music.adding);
        writeList(file, v);
        toast("Added to " + n);
        music.donePicking();
    } else { writeList(file, v); music.go(LISTS); }
}

// ---------------- recorder / audio player ----------------
struct Recorder : App {
    static constexpr int RATE = 16000, N = 1024;
    std::vector<String> files;
    ListView list;
    Confirm confirm;
    bool rec = false;
    File f;
    int16_t* buf = nullptr;
    uint32_t idx = 0, bytes = 0;
    float wave[40] = {0}, t = 0;

    const char* title() override { return "Recorder"; }
    bool keepAwake() override { return rec; }
    void refresh() {
        files.clear();
        if (sdReady()) scan("/recordings", files, 0);
        std::sort(files.begin(), files.end());
        list.setCount(files.size() + 1);
    }
    void enter() override { refresh(); }
    void leave() override { if (rec) finish(); }

    void header() {
        uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,
                         0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0};
        auto put = [&](int at, uint32_t v) { memcpy(h + at, &v, 4); };
        put(4, bytes + 36); put(24, RATE); put(28, RATE * 2); put(40, bytes);
        f.seek(0); f.write(h, 44);
    }
    void start() {
        if (!sdReady()) { toast("No microSD card"); return; }
        buf = (int16_t*)malloc(4 * N * sizeof(int16_t));
        if (!buf) { toast("Not enough memory"); return; }
        String path;
        for (int i = 1; i < 1000; i++) {
            char n[32]; snprintf(n, sizeof(n), "/recordings/rec%03d.wav", i);
            if (!SD.exists(n)) { path = n; break; }
        }
        if (path.length()) f = SD.open(path, FILE_WRITE);
        if (!f) { free(buf); buf = nullptr; toast("Can't create file"); return; }
        music.release(); audio::stop(); audio::speakerOff();
        bytes = 0; idx = 0; t = 0;
        header();
        M5Cardputer.Mic.begin();
        rec = true;
    }
    void save(int16_t* p) {
        if (f.write((uint8_t*)p, N * 2) != N * 2) toast("Card full?");
        else bytes += N * 2;
        int peak = 0;
        for (int i = 0; i < N; i += 8) peak = std::max(peak, abs((int)p[i]));
        memmove(wave, wave + 1, sizeof(float) * 39);
        wave[39] = std::min(1.f, peak / 12000.f);
    }
    void finish() {
        while (M5Cardputer.Mic.isRecording()) delay(1);
        bytes -= std::min<uint32_t>(bytes, 3 * N * 2);      // last ~0.2 s, plus the unwritten buffers
        M5Cardputer.Mic.end();
        // Mic.end() powers the whole audio chip down and the amplifier then hums:
        // bring the speaker side back and push a little silence through it
        audio::speakerOn();
        static const int16_t quiet[512] = {0};
        M5Cardputer.Speaker.playRaw(quiet, 512, RATE, false, 1, 0);
        header(); f.close();
        free(buf); buf = nullptr; rec = false;
        refresh();
        toast("Saved");
    }
    void key(const Ev& e) override {
        if (rec) { if (e.k == K::Enter || e.k == K::Back) finish(); return; }
        if (e.k == K::Back) { closeApp(); return; }
        if (e.k == K::Char && e.c == 'r') { start(); return; }
        if (list.key(e)) return;
        int i = list.sel - 1;
        if (e.k == K::Enter) {
            if (i < 0) start();
            else if (audio::playing()) audio::stop();
            else { music.release(); if (!audio::play(files[i])) toast("Can't play that"); }
        } else if (e.k == K::Del && i >= 0 && confirm.ask(i)) {
            audio::stop(); SD.remove(files[i]); refresh();
        }
    }
    void update(float dt) override {
        t += dt; list.update(dt);
        if (!rec) return;
        // keep two buffers queued; write each one once the mic is done with it
        while (M5Cardputer.Mic.isRecording() < 2) {
            if (idx >= 5) save(buf + ((idx - 2) % 4) * N);
            M5Cardputer.Mic.record(buf + (idx % 4) * N, N, RATE);
            idx++;
        }
    }
    void draw(int ox) override {
        if (!rec) {
            list.draw(ox, [this](int i) { return i == 0 ? String("+ New recording") : noExt(files[i - 1]); });
            return;
        }
        gfx.fillSmoothCircle(ox + 24, 36, 7 + (int)(2 * sinf(t * 5)), C_RED);
        gfx.setFont(&fonts::Font4); gfx.setTextColor(C_TEXT);
        uint32_t s = bytes / (RATE * 2);
        char b[16]; snprintf(b, sizeof(b), "%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
        gfx.drawString(b, ox + 42, 25);
        for (int i = 0; i < 40; i++) {
            int h = 2 + (int)(wave[i] * 56);
            gfx.fillRoundRect(ox + 2 + i * 6, 84 - h / 2, 4, h, 2, accentColor());
        }
        gfx.setFont(&fonts::Font2); gfx.setTextColor(C_DIM);
        gfx.drawString("enter = stop and save", ox + 50, 118);
    }
} recorder;
}  // namespace

App* musicApp() { return &music; }
void musicKey(bool stop) {            // Ctrl+Space and Ctrl+X, from any screen
    if (stop) music.stopSong(); else music.toggle();
}
void musicRelease() { music.release(); }
void musicLibrary(std::vector<String>& out) {
    if (sdReady()) scan("/music", out, 2);
    std::sort(out.begin(), out.end());
}
void musicPlayFile(const String& path) {
    openApp(&music);                   // loads the library
    auto it = std::find(music.tracks.begin(), music.tracks.end(), path);
    if (it == music.tracks.end()) { toast("Song is gone"); return; }
    music.queue = music.tracks;
    music.play(it - music.tracks.begin());
    music.now = true;
}
void musicSkip() { if (music.mine) music.step(1); }
App* recorderApp() { return &recorder; }
