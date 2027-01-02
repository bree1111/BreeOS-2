#include "audio.h"
#include "core.h"
#include "vorbis.h"
#include "memreport.h"
#include <AudioFileSourceFS.h>
#include <AudioGeneratorMP3.h>
#include "flac_lite.h"
#include <AudioGeneratorWAV.h>
#include <AudioGeneratorAAC.h>

namespace {
volatile uint8_t levels[32];
volatile uint8_t levelHead = 0;

// Hands decoded samples to M5's speaker driver (drives the ES8311 on the ADV)
class M5Out : public AudioOutput {
    static constexpr size_t N = 1536;
    int16_t b[3][N];
    size_t n = 0; int cur = 0;
public:
    volatile uint64_t frames = 0;
    bool begin() override { n = 0; return true; }
    bool ConsumeSample(int16_t s[2]) override {
        int16_t l = s[0], r = channels == 1 ? s[0] : s[1];
        if (n + 2 > N) { push(); return false; }
        b[cur][n++] = l; b[cur][n++] = r;
        return true;
    }
    void push() {
        if (!n) return;
        while (M5Cardputer.Speaker.isPlaying(0) == 2) vTaskDelay(1);
        int peak = 0;
        for (size_t i = 0; i < n; i += 16) peak = std::max(peak, abs((int)b[cur][i]));
        levels[levelHead] = std::min(31, peak >> 9);
        levelHead = (levelHead + 1) & 31;
        M5Cardputer.Speaker.playRaw(b[cur], n, hertz, true, 1, 0);
        frames += n / 2;
        cur = (cur + 1) % 3; n = 0;
    }
    uint32_t seconds() { return hertz ? frames / hertz : 0; }
    bool stop() override { n = 0; M5Cardputer.Speaker.stop(0); return true; }
};

M5Out* out;
AudioFileSource* src = nullptr;
AudioGenerator* gen = nullptr;
SemaphoreHandle_t lock;          // guards src/gen
volatile bool isLoaded = false, isPaused = false, finished = false, failed = false;
volatile float prog = 0;
volatile uint32_t bytePos = 0, baseSec = 0;

String reason, kind;
uint32_t blockAtStart = 0;             // why the last file didn't play
uint32_t freeAtStart = 0;

// what the file really is, when that explains a refusal
String describe(const String& path, const String& e) {
    File f = SD.open(path);
    if (!f) return "can't open the file";
    uint8_t h[64] = {0};
    size_t n = f.read(h, sizeof(h));
    f.close();
    if (!n) return "file is empty";
    if (e == "ogg" && n > 36 && !memcmp(h + 28, "OpusHead", 8)) return "Opus isn't supported";
    if (e == "ogg" && memcmp(h, "OggS", 4)) return "not a real OGG file";
    if (e == "flac" && n > 22 && !memcmp(h, "fLaC", 4)) {
        uint32_t block = h[10] << 8 | h[11], rate = h[18] << 12 | h[19] << 4 | h[20] >> 4;
        int bits = (((h[20] & 1) << 4) | (h[21] >> 4)) + 1;
        if (block > 4608 || rate > 48000) return "hi-res FLAC " + String(rate / 1000) + "kHz " + bits + "-bit";
    }
    if (e == "mp3" && n > 8 && !memcmp(h + 4, "ftyp", 4)) return "really an M4A file";
    return "";
}
void fail(const String& path, const char* what) {
    String d = describe(path, kind);
    if (!d.length()) d = kind == "ogg" && freeAtStart < 165000 ? String("OGG needs 160K, had ") + freeAtStart / 1024 + "K"
                                                              : String(what) + " (" + freeAtStart / 1024 + "K, " + blockAtStart / 1024 + "K)";
    reason = d;
}
String current;

void release() {                 // call with lock held
    if (gen) { if (gen->isRunning()) gen->stop(); delete gen; gen = nullptr; }
    if (src) { src->close(); delete src; src = nullptr; }
    if (out) out->stop();
    isLoaded = false; isPaused = false;
}

void task(void*) {
    for (;;) {
        bool busy = false;
        xSemaphoreTake(lock, portMAX_DELAY);
        if (gen && !isPaused) {
            busy = true;
            if (gen->loop()) {
                if (src->getSize()) prog = (float)src->getPos() / src->getSize();
                bytePos = src->getPos();
            } else {
                out->push();
                while (M5Cardputer.Speaker.isPlaying(0)) vTaskDelay(1);
                bool silent = out->frames == 0;      // decoder gave up before any sound
                if (silent) { mem::mark("no sound"); mem::snapshot(); }
                release();
                if (silent) { fail(current, "no sound decoded"); failed = true; } else finished = true;
            }
        }
        xSemaphoreGive(lock);
        vTaskDelay(busy ? 1 : 10);   // always yield so stop() and the watchdog get a turn
    }
}

String ext(const String& p) { String e = p.substring(p.lastIndexOf('.') + 1); e.toLowerCase(); return e; }
}  // namespace

namespace audio {
void begin() {
    out = new M5Out();
    lock = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCore(task, "audio", 8192, nullptr, 2, nullptr, 0);
}
bool supported(const String& name) {
    if (name.startsWith(".")) return false;
    String e = ext(name);
    return e == "mp3" || e == "flac" || e == "ogg" || e == "wav" || e == "aac";
}
bool play(const String& path, uint32_t fromByte, uint32_t fromSec) {
    xSemaphoreTake(lock, portMAX_DELAY);
    release();
    finished = false; failed = false; prog = 0; out->frames = 0; bytePos = 0; baseSec = 0;
    String e = ext(path);
    freeMemoryFor(e);
    current = path; kind = e; reason = ""; freeAtStart = ESP.getFreeHeap(); blockAtStart = ESP.getMaxAllocHeap();
    mem::mark(("play " + e).c_str());
    if (ESP.getFreeHeap() < 45000) {                // decoders crash when starved
        reason = "low memory (" + String(freeAtStart / 1024) + "K)";
        failed = true;
        xSemaphoreGive(lock);
        return false;
    }
    src = new AudioFileSourceFS(SD);
    bool ok = src->open(path.c_str());
    if (ok) {
        if (e == "mp3") {          // skip the ID3 tag (cover art can be large)
            uint8_t h[10];
            if (src->read(h, 10) == 10 && !memcmp(h, "ID3", 3))
                src->seek(10 + ((h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127)), SEEK_SET);
            else src->seek(0, SEEK_SET);
            gen = new AudioGeneratorMP3();
        }
        else if (e == "flac") gen = new FlacLite();
        else if (e == "ogg")  gen = new AudioGeneratorVorbis();
        else if (e == "aac")  gen = new AudioGeneratorAAC();
        else                  gen = new AudioGeneratorWAV();
        ok = gen->begin(src, out);
        // resume: back up a little (decoders read ahead), then let the decoder resync
        if (ok && fromByte > 32768 && fromByte < src->getSize()) {
            uint32_t at = (fromByte - 16384) & ~3u;
            if (e == "wav") at += 44 & 3;
            if (e == "flac") { static_cast<FlacLite*>(gen)->seekTo(at); baseSec = fromSec; bytePos = at; }
            else if (src->seek(at, SEEK_SET)) { baseSec = fromSec; bytePos = at; }
        }
    }
    mem::mark(ok ? "decoder ready" : "decoder refused");
    if (ok) isLoaded = true;
    else {
        mem::snapshot();
        bool opened = src->isOpen();
        release();
        fail(path, opened ? "decoder couldn't start" : "can't open the file");
        failed = true;
    }
    xSemaphoreGive(lock);
    return ok;
}
void stop() { xSemaphoreTake(lock, portMAX_DELAY); release(); finished = false; prog = 0; baseSec = 0; out->frames = 0; xSemaphoreGive(lock); }
void togglePause() { if (isLoaded) isPaused = !isPaused; }
bool playing() { return isLoaded; }
bool paused() { return isPaused; }
bool takeFinished() { bool f = finished; finished = false; return f; }
String why() { return reason; }
bool takeError() { bool f = failed; failed = false; return f; }
float progress() { return prog; }
uint32_t elapsedSec() { return baseSec + out->seconds(); }
uint32_t position() { return bytePos; }
uint8_t level(int i) { return levels[(levelHead + i) & 31]; }
void speakerOff() { M5Cardputer.Speaker.end(); }
void speakerOn() { M5Cardputer.Speaker.begin(); M5Cardputer.Speaker.setVolume(cfg.volume); }
}  // namespace audio
