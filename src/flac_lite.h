// A small FLAC decoder. libFLAC wants about 90K, which the Cardputer can't always find.
// This one needs one buffer per channel (16K for ordinary 4096-sample blocks) plus 2K,
// decodes straight into them, and can pick up from the middle of a file.
#pragma once
#include <AudioGenerator.h>

class FlacLite : public AudioGenerator {
public:
    FlacLite() { running = false; file = nullptr; output = nullptr; }
    ~FlacLite() override { drop(); }
    bool begin(AudioFileSource* source, AudioOutput* out) override;
    bool loop() override;
    bool stop() override { bool was = running; running = false; drop(); return was; }
    bool isRunning() override { return running; }
    void seekTo(uint32_t pos);          // jump; playback continues at the next whole frame

private:
    static constexpr int IN = 2048;
    uint8_t* in = nullptr;
    int32_t* ch[2] = {nullptr, nullptr};
    int inLen = 0, inPos = 0, bits = 0;
    uint64_t cache = 0;                 // unread bits, left aligned
    bool eof = false;
    uint32_t maxBlock = 0, rate = 0, block = 0, at = 0;
    int channels = 0, depth = 0;

    void drop();
    void refill();
    uint32_t get(int n);
    int32_t getSigned(int n);
    uint32_t unary();
    void align() { int n = bits & 7; cache <<= n; bits -= n; }
    bool header(uint8_t second, int& assignment);
    bool residual(int32_t* d, int order);
    bool subframe(int32_t* d, int bps);
    bool frame();
};
