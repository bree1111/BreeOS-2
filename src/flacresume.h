// Resume for FLAC: hand the decoder the file's STREAMINFO header, then carry on from mid-file
#pragma once
#include <AudioFileSource.h>

class FlacResume : public AudioFileSource {
    AudioFileSource* f;
    uint8_t head[42];               // "fLaC" + STREAMINFO block
    uint32_t sent = 0;
public:
    bool valid = false;
    FlacResume(AudioFileSource* file, uint32_t at) : f(file) {
        uint8_t id3[10];
        uint32_t start = 0;
        f->seek(0, SEEK_SET);
        if (f->read(id3, 10) == 10 && !memcmp(id3, "ID3", 3))
            start = 10 + ((id3[6] & 127) << 21 | (id3[7] & 127) << 14 | (id3[8] & 127) << 7 | (id3[9] & 127));
        f->seek(start, SEEK_SET);
        valid = f->read(head, 42) == 42 && !memcmp(head, "fLaC", 4) && (head[4] & 127) == 0 && at < f->getSize();
        head[4] |= 0x80;            // "this is the last header block"
        f->seek(valid ? at : 0, SEEK_SET);
        if (!valid) sent = 42;      // behave as a plain file
    }
    ~FlacResume() override { delete f; }
    uint32_t read(void* data, uint32_t len) override {
        if (sent >= 42) return f->read(data, len);
        uint32_t n = len < 42 - sent ? len : 42 - sent;
        memcpy(data, head + sent, n);
        sent += n;
        return n;
    }
    bool seek(int32_t pos, int dir) override { sent = 42; return f->seek(pos, dir); }
    bool close() override { return f->close(); }
    bool isOpen() override { return f->isOpen(); }
    uint32_t getSize() override { return f->getSize(); }
    uint32_t getPos() override { return f->getPos(); }
};
