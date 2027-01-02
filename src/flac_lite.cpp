#include "flac_lite.h"
#include <stdlib.h>
#include <string.h>

void FlacLite::drop() {
    free(in); free(ch[0]); free(ch[1]);
    in = nullptr; ch[0] = ch[1] = nullptr;
}

void FlacLite::refill() {
    while (bits <= 56) {
        if (inPos >= inLen) {
            inLen = file->read(in, IN);
            inPos = 0;
            if (inLen <= 0) { inLen = 0; eof = true; return; }
        }
        cache |= (uint64_t)in[inPos++] << (56 - bits);
        bits += 8;
    }
}

uint32_t FlacLite::get(int n) {                 // n = 0..32
    if (!n) return 0;
    if (bits < n) refill();
    uint32_t v = cache >> (64 - n);
    cache <<= n;
    bits = bits > n ? bits - n : 0;
    return v;
}

int32_t FlacLite::getSigned(int n) {
    if (!n) return 0;
    uint32_t v = get(n) << (32 - n);
    return (int32_t)v >> (32 - n);
}

uint32_t FlacLite::unary() {                    // zeros before the next one
    uint32_t zeros = 0;
    for (;;) {
        if (cache) {
            int z = __builtin_clzll(cache);
            if (z < bits) {
                cache <<= z; cache <<= 1;
                bits -= z + 1;
                return zeros + z;
            }
        }
        zeros += bits;
        cache = 0; bits = 0;
        refill();
        if (!bits) return zeros;                // end of file
    }
}

static uint8_t crc8(uint8_t c, uint8_t b) {
    c ^= b;
    for (int i = 0; i < 8; i++) c = c & 0x80 ? (c << 1) ^ 7 : c << 1;
    return c;
}

// The frame header after its first byte (0xFF). Its checksum rejects false starts.
bool FlacLite::header(uint8_t second, int& assignment) {
    uint8_t crc = crc8(crc8(0, 0xFF), second);
    auto byte = [&]() { uint8_t b = get(8); crc = crc8(crc, b); return b; };
    uint8_t a = byte(), b = byte();
    int sizeCode = a >> 4, rateCode = a & 15, depthCode = (b >> 1) & 7;
    assignment = b >> 4;
    if (!sizeCode || rateCode == 15 || assignment > 10 || depthCode == 3 || (b & 1)) return false;
    uint8_t first = byte();                     // frame or sample number, UTF-8 style
    if (first & 0x80) {
        int extra = 0;
        for (uint8_t m = 0x40; first & m; m >>= 1) extra++;
        if (!extra || extra > 6) return false;
        while (extra--) if ((byte() & 0xC0) != 0x80) return false;
    }
    if (sizeCode == 1) block = 192;
    else if (sizeCode <= 5) block = 576 << (sizeCode - 2);
    else if (sizeCode == 6) block = byte() + 1;
    else if (sizeCode == 7) { uint32_t h = byte(); block = (h << 8 | byte()) + 1; }
    else block = 256 << (sizeCode - 8);
    if (rateCode == 12) byte();
    else if (rateCode == 13 || rateCode == 14) { byte(); byte(); }
    uint8_t want = crc;
    if (get(8) != want) return false;
    static const uint8_t DEPTHS[8] = {0, 8, 12, 0, 16, 20, 24, 32};
    if (depthCode && DEPTHS[depthCode] != depth) return false;
    if ((assignment < 8 ? assignment + 1 : 2) != channels) return false;
    return block <= maxBlock;
}

bool FlacLite::residual(int32_t* d, int order) {
    int method = get(2);
    if (method > 1) return false;
    int paramBits = method ? 5 : 4, escape = method ? 31 : 15;
    int porder = get(4);
    uint32_t each = block >> porder;
    if ((each << porder) != block || each < (uint32_t)order) return false;
    uint32_t i = order;
    for (int p = 0; p < (1 << porder); p++) {
        uint32_t end = (p + 1) * each;
        int k = get(paramBits);
        if (k == escape) {
            int n = get(5);
            while (i < end) d[i++] = getSigned(n);
        } else {
            while (i < end) {
                uint32_t v = unary() << k;
                v |= get(k);
                d[i++] = (int32_t)(v >> 1) ^ -(int32_t)(v & 1);
            }
        }
        if (eof && !bits) return false;
    }
    return true;
}

bool FlacLite::subframe(int32_t* d, int bps) {
    if (get(1)) return false;
    int type = get(6), wasted = 0;
    if (get(1)) wasted = unary() + 1;
    bps -= wasted;
    if (bps < 1) return false;

    if (type == 0) {                                    // constant
        int32_t v = getSigned(bps);
        for (uint32_t i = 0; i < block; i++) d[i] = v;
    } else if (type == 1) {                             // verbatim
        for (uint32_t i = 0; i < block; i++) d[i] = getSigned(bps);
    } else if (type >= 8 && type <= 12) {               // fixed predictor
        int order = type - 8;
        if (block < (uint32_t)order) return false;
        for (int i = 0; i < order; i++) d[i] = getSigned(bps);
        if (!residual(d, order)) return false;
        uint32_t* u = (uint32_t*)d;                     // unsigned: wraps instead of overflowing
        if (order == 1) for (uint32_t i = 1; i < block; i++) u[i] += u[i - 1];
        if (order == 2) for (uint32_t i = 2; i < block; i++) u[i] += 2 * u[i - 1] - u[i - 2];
        if (order == 3) for (uint32_t i = 3; i < block; i++) u[i] += 3 * u[i - 1] - 3 * u[i - 2] + u[i - 3];
        if (order == 4) for (uint32_t i = 4; i < block; i++) u[i] += 4 * u[i - 1] - 6 * u[i - 2] + 4 * u[i - 3] - u[i - 4];
    } else if (type >= 32) {                            // LPC
        int order = type - 31;
        if (block < (uint32_t)order) return false;
        for (int i = 0; i < order; i++) d[i] = getSigned(bps);
        int precision = get(4) + 1, shift = getSigned(5);
        if (precision == 16 || shift < 0) return false;
        int32_t coef[32];
        for (int i = 0; i < order; i++) coef[i] = getSigned(precision);
        if (!residual(d, order)) return false;
        int growth = 0;
        while ((1 << growth) < order) growth++;
        if (bps + precision + growth <= 32) {           // 32-bit maths is enough (16-bit audio)
            for (uint32_t i = order; i < block; i++) {
                uint32_t sum = 0;                       // unsigned: damaged data wraps harmlessly
                for (int j = 0; j < order; j++) sum += (uint32_t)coef[j] * (uint32_t)d[i - 1 - j];
                d[i] = (int32_t)((uint32_t)d[i] + (uint32_t)((int32_t)sum >> shift));
            }
        } else {
            for (uint32_t i = order; i < block; i++) {
                int64_t sum = 0;
                for (int j = 0; j < order; j++) sum += (int64_t)coef[j] * d[i - 1 - j];
                d[i] = (int32_t)((uint32_t)d[i] + (uint32_t)(sum >> shift));
            }
        }
    } else return false;

    if (wasted) for (uint32_t i = 0; i < block; i++) d[i] = (int32_t)((uint32_t)d[i] << wasted);
    return true;
}

// Decode the next good frame, skipping anything damaged
bool FlacLite::frame() {
    align();
    uint8_t prev = 0;
    for (;;) {
        if (eof && bits < 8) return false;
        uint8_t b = get(8);
        if (prev != 0xFF || (b & 0xFE) != 0xF8) { prev = b; continue; }
        prev = 0;
        int a;
        if (!header(b, a)) continue;
        bool ok = subframe(ch[0], depth + (a == 9));
        if (ok && channels == 2) ok = subframe(ch[1], depth + (a == 8 || a == 10));
        if (!ok) { align(); continue; }
        align();
        get(16);                                        // frame checksum
        int32_t *l = ch[0], *r = ch[1];
        if (a == 8) for (uint32_t i = 0; i < block; i++) r[i] = (uint32_t)l[i] - (uint32_t)r[i];   // left, side
        if (a == 9) for (uint32_t i = 0; i < block; i++) l[i] = (uint32_t)l[i] + (uint32_t)r[i];   // side, right
        if (a == 10) for (uint32_t i = 0; i < block; i++) {                             // mid, side
            int32_t side = r[i], mid = (int32_t)((uint32_t)l[i] << 1) | (side & 1);
            l[i] = (int32_t)((uint32_t)mid + (uint32_t)side) >> 1;
            r[i] = (int32_t)((uint32_t)mid - (uint32_t)side) >> 1;
        }
        return true;
    }
}

void FlacLite::seekTo(uint32_t pos) {
    if (!running || !file->seek(pos, SEEK_SET)) return;
    inLen = inPos = bits = 0;
    cache = 0; eof = false; block = at = 0;
}

bool FlacLite::begin(AudioFileSource* source, AudioOutput* out) {
    drop();
    running = false;
    file = source; output = out;
    if (!file || !output || !file->isOpen()) return false;
    inLen = inPos = bits = 0;
    cache = 0; eof = false; block = at = 0; maxBlock = 0;

    uint8_t h[34];
    if (file->read(h, 4) != 4) return false;
    if (!memcmp(h, "ID3", 3)) {                         // some taggers put an ID3 block first
        uint8_t s[6];
        if (file->read(s, 6) != 6) return false;
        if (!file->seek(10 + ((s[2] & 127) << 21 | (s[3] & 127) << 14 | (s[4] & 127) << 7 | (s[5] & 127)), SEEK_SET)) return false;
        if (file->read(h, 4) != 4) return false;
    }
    if (memcmp(h, "fLaC", 4)) return false;
    for (bool last = false; !last;) {                   // metadata blocks
        if (file->read(h, 4) != 4) return false;
        last = h[0] & 0x80;
        int type = h[0] & 0x7F;
        uint32_t len = (uint32_t)h[1] << 16 | h[2] << 8 | h[3];
        if (type == 0 && len == 34) {
            if (file->read(h, 34) != 34) return false;
            maxBlock = h[2] << 8 | h[3];
            rate = (uint32_t)h[10] << 12 | h[11] << 4 | h[12] >> 4;
            channels = ((h[12] >> 1) & 7) + 1;
            depth = (((h[12] & 1) << 4) | (h[13] >> 4)) + 1;
        } else if (!file->seek(len, SEEK_CUR)) return false;    // cover art and tags
    }
    if (maxBlock < 16 || maxBlock > 16384 || channels > 2 || depth < 8 || depth > 24 || !rate) return false;

    in = (uint8_t*)malloc(IN);
    for (int i = 0; i < channels; i++) ch[i] = (int32_t*)malloc(maxBlock * sizeof(int32_t));
    if (!in || !ch[0] || (channels == 2 && !ch[1])) { drop(); return false; }
    output->SetRate(rate);
    output->SetBitsPerSample(16);
    output->SetChannels(channels);
    if (!output->begin()) { drop(); return false; }
    running = true;
    return true;
}

bool FlacLite::loop() {
    if (!running) return false;
    if (at >= block) {
        if (!frame()) { running = false; return false; }
        at = 0;
    }
    while (at < block) {
        int32_t l = ch[0][at], r = channels == 2 ? ch[1][at] : l;
        int16_t s[2];
        s[0] = depth > 16 ? l >> (depth - 16) : (int32_t)((uint32_t)l << (16 - depth));
        s[1] = depth > 16 ? r >> (depth - 16) : (int32_t)((uint32_t)r << (16 - depth));
        if (!output->ConsumeSample(s)) break;           // speaker queue is full; come back
        at++;
    }
    return true;
}
