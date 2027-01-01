// Save the frame buffer as a 24-bit BMP
#pragma once
#include <M5GFX.h>

template <class Out>
bool writeBmp(M5Canvas& c, Out& out) {
    const int w = c.width(), h = c.height(), row = (w * 3 + 3) & ~3;
    uint8_t head[54] = {'B', 'M'};
    auto put = [&](int at, uint32_t v) { for (int i = 0; i < 4; i++) head[at + i] = v >> (8 * i); };
    put(2, 54 + row * h); put(10, 54); put(14, 40); put(18, w); put(22, h);
    head[26] = 1; head[28] = 24; put(34, row * h);
    if (out.write(head, 54) != 54) return false;
    uint8_t line[240 * 3 + 4] = {0};
    if (w > 240) return false;
    for (int y = h - 1; y >= 0; y--) {                 // BMP rows run bottom to top
        for (int x = 0; x < w; x++) {
            auto p = c.readPixelRGB(x, y);
            line[x * 3] = p.b; line[x * 3 + 1] = p.g; line[x * 3 + 2] = p.r;
        }
        if (out.write(line, row) != (size_t)row) return false;
    }
    return true;
}
