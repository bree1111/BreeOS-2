#include "audio.h"
#include "core.h"
#include "vorbis.h"
#include <AudioFileSourceFS.h>
#include <AudioGeneratorMP3.h>
#include <AudioGeneratorFLAC.h>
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
AudioFileSourceFS* src = nullptr;
AudioGenerator* gen = nullptr;
SemaphoreHandle_t lock;          // guards src/gen
volatile bool isLoaded = false, isPaused = false, finished = false, failed = false;
volatile float prog = 0;
volatile uint32_t bytePos = 0, baseSec = 0;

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
                release();
                if (silent) failed = true; else finished = true;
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
    if (ESP.getFreeHeap() < 45000) {                // decoders crash when starved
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
        else if (e == "flac") gen = new AudioGeneratorFLAC();
        else if (e == "ogg")  gen = new AudioGeneratorVorbis();
        else if (e == "aac")  gen = new AudioGeneratorAAC();
        else                  gen = new AudioGeneratorWAV();
        ok = gen->begin(src, out);
        // resume: back up a little (decoders read ahead), then let the decoder resync
        if (ok && fromByte > 32768 && fromByte < src->getSize()) {
            uint32_t at = (fromByte - 16384) & ~3u;
            if (e == "wav") at += 44 & 3;
            if (src->seek(at, SEEK_SET)) { baseSec = fromSec; bytePos = at; }
        }
    }
    if (ok) isLoaded = true; else { release(); failed = true; }
    xSemaphoreGive(lock);
    return ok;
}
void stop() { xSemaphoreTake(lock, portMAX_DELAY); release(); finished = false; xSemaphoreGive(lock); }
void togglePause() { if (isLoaded) isPaused = !isPaused; }
bool playing() { return isLoaded; }
bool paused() { return isPaused; }
bool takeFinished() { bool f = finished; finished = false; return f; }
bool takeError() { bool f = failed; failed = false; return f; }
float progress() { return prog; }
uint32_t elapsedSec() { return baseSec + out->seconds(); }
uint32_t position() { return bytePos; }
uint8_t level(int i) { return levels[(levelHead + i) & 31]; }
void speakerOff() { M5Cardputer.Speaker.end(); }
void speakerOn() { M5Cardputer.Speaker.begin(); M5Cardputer.Speaker.setVolume(cfg.volume); }
}  // namespace audio
