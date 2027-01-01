#pragma once
#include <AudioGenerator.h>
#include <ogg.h>
#include <vorbis-tremor.h>

// OGG Vorbis decoder (integer "Tremor") presented as an ESP8266Audio generator
class AudioGeneratorVorbis : public AudioGenerator {
    OggVorbis_File vf;
    int16_t buf[512];
    int len = 0, ptr = 0, section = 0;
    bool opened = false;
    static size_t rd(void* p, size_t s, size_t n, void* src) {
        return ((AudioFileSource*)src)->read(p, s * n) / s;
    }
    static int cl(void*) { return 0; }
public:
    AudioGeneratorVorbis() { running = false; }
    ~AudioGeneratorVorbis() override { stop(); }
    bool begin(AudioFileSource* source, AudioOutput* out) override {
        file = source; output = out;
        ov_callbacks cb = {rd, nullptr, cl, nullptr};   // stream only: saves RAM
        if (ov_open_callbacks(source, &vf, nullptr, 0, cb) < 0) return false;
        opened = true;
        vorbis_info* vi = ov_info(&vf, -1);
        if (!vi || vi->channels > 2) return false;
        output->SetRate(vi->rate);
        output->SetChannels(vi->channels);
        output->begin();
        running = true;
        return true;
    }
    bool loop() override {
        if (!running) return false;
        int ch = ov_info(&vf, -1)->channels;
        for (int guard = 0; guard < 2048; guard++) {
            if (ptr >= len) {
                long n = ov_read(&vf, (char*)buf, sizeof(buf), &section);
                if (n == OV_HOLE) continue;
                if (n <= 0) { running = false; return false; }
                len = n / 2; ptr = 0;
            }
            int16_t s[2] = {buf[ptr], buf[ch == 2 ? ptr + 1 : ptr]};
            if (!output->ConsumeSample(s)) break;
            ptr += ch;
        }
        return true;
    }
    bool stop() override {
        if (opened) { ov_clear(&vf); opened = false; }
        running = false;
        return true;
    }
};
