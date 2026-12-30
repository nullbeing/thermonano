#ifndef THERMONANO_CANVAS_H
#define THERMONANO_CANVAS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tn {

constexpr inline uint16_t rgb565(int r, int g, int b) {
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

inline uint16_t mix565(uint16_t a, uint16_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const int ar = ((a >> 11) & 0x1F) << 3;
    const int ag = ((a >> 5) & 0x3F) << 2;
    const int ab = (a & 0x1F) << 3;
    const int br = ((b >> 11) & 0x1F) << 3;
    const int bg = ((b >> 5) & 0x3F) << 2;
    const int bb = (b & 0x1F) << 3;
    const int r = static_cast<int>(ar + (br - ar) * t);
    const int g = static_cast<int>(ag + (bg - ag) * t);
    const int bl = static_cast<int>(ab + (bb - ab) * t);
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3));
}

class Canvas {
public:
    Canvas(int width, int height);

    int width() const { return width_; }
    int height() const { return height_; }
    uint16_t* data() { return pixels_.data(); }
    const uint16_t* data() const { return pixels_.data(); }

    void clear(uint16_t color);
    void copyFrom(const Canvas& other);

    void pixel(int x, int y, uint16_t color);
    void blendPixel(int x, int y, uint16_t color, float alpha);
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void blendRect(int x, int y, int w, int h, uint16_t color, float alpha);
    void hline(int x0, int x1, int y, uint16_t color);
    void vline(int x, int y0, int y1, uint16_t color);
    void line(int x0, int y0, int x1, int y1, uint16_t color);
    void blendLine(int x0, int y0, int x1, int y1, uint16_t color,
                   float alpha0, float alpha1);
    void ring(int cx, int cy, int radius, uint16_t color);
    void blendRing(int cx, int cy, int radius, uint16_t color, float alpha);
    void filledCircle(int cx, int cy, int radius, uint16_t color, float alpha);

private:
    int width_;
    int height_;
    std::vector<uint16_t> pixels_;
};

}  // namespace tn

#endif
