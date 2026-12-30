#include "canvas.h"

namespace tn {

Canvas::Canvas(int width, int height)
    : width_(width), height_(height),
      pixels_(static_cast<size_t>(width) * static_cast<size_t>(height), 0) {}

void Canvas::clear(uint16_t color) {
    std::fill(pixels_.begin(), pixels_.end(), color);
}

void Canvas::copyFrom(const Canvas& other) {
    if (other.width_ != width_ || other.height_ != height_) return;
    std::memcpy(pixels_.data(), other.pixels_.data(),
                pixels_.size() * sizeof(uint16_t));
}

void Canvas::pixel(int x, int y, uint16_t color) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    pixels_[static_cast<size_t>(y) * width_ + x] = color;
}

void Canvas::blendPixel(int x, int y, uint16_t color, float alpha) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    if (alpha <= 0.0f) return;
    if (alpha >= 1.0f) {
        pixels_[static_cast<size_t>(y) * width_ + x] = color;
        return;
    }
    const uint16_t dst = pixels_[static_cast<size_t>(y) * width_ + x];
    const int dr = (dst >> 11) & 0x1F;
    const int dg = (dst >> 5) & 0x3F;
    const int db = dst & 0x1F;
    const int sr = (color >> 11) & 0x1F;
    const int sg = (color >> 5) & 0x3F;
    const int sb = color & 0x1F;
    const int r = dr + static_cast<int>((sr - dr) * alpha + 0.5f);
    const int g = dg + static_cast<int>((sg - dg) * alpha + 0.5f);
    const int b = db + static_cast<int>((sb - db) * alpha + 0.5f);
    pixels_[static_cast<size_t>(y) * width_ + x] =
        static_cast<uint16_t>((std::clamp(r, 0, 31) << 11) |
                              (std::clamp(g, 0, 63) << 5) |
                              std::clamp(b, 0, 31));
}

void Canvas::fillRect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(width_, x + w);
    const int y1 = std::min(height_, y + h);
    for (int yy = y0; yy < y1; ++yy) {
        uint16_t* row = pixels_.data() + static_cast<size_t>(yy) * width_;
        std::fill(row + x0, row + x1, color);
    }
}

void Canvas::blendRect(int x, int y, int w, int h, uint16_t color, float alpha) {
    if (w <= 0 || h <= 0 || alpha <= 0.0f) return;
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = std::min(width_, x + w);
    const int y1 = std::min(height_, y + h);
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
            blendPixel(xx, yy, color, alpha);
        }
    }
}

void Canvas::hline(int x0, int x1, int y, uint16_t color) {
    if (x1 < x0) std::swap(x0, x1);
    if (y < 0 || y >= height_) return;
    x0 = std::max(0, x0);
    x1 = std::min(width_ - 1, x1);
    for (int x = x0; x <= x1; ++x) pixel(x, y, color);
}

void Canvas::vline(int x, int y0, int y1, uint16_t color) {
    if (y1 < y0) std::swap(y0, y1);
    if (x < 0 || x >= width_) return;
    y0 = std::max(0, y0);
    y1 = std::min(height_ - 1, y1);
    for (int y = y0; y <= y1; ++y) pixel(x, y, color);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint16_t color) {
    int dx = std::abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void Canvas::blendLine(int x0, int y0, int x1, int y1, uint16_t color,
                       float alpha0, float alpha1) {
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int steps = std::max(std::abs(dx), std::abs(dy));
    if (steps == 0) {
        blendPixel(x0, y0, color, alpha0);
        return;
    }
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const int x = x0 + static_cast<int>(std::lround(dx * t));
        const int y = y0 + static_cast<int>(std::lround(dy * t));
        blendPixel(x, y, color, alpha0 + (alpha1 - alpha0) * t);
    }
}

void Canvas::ring(int cx, int cy, int radius, uint16_t color) {
    blendRing(cx, cy, radius, color, 1.0f);
}

void Canvas::blendRing(int cx, int cy, int radius, uint16_t color, float alpha) {
    if (radius < 0) return;
    int x = radius;
    int y = 0;
    int err = 1 - radius;
    while (x >= y) {
        blendPixel(cx + x, cy + y, color, alpha);
        blendPixel(cx + y, cy + x, color, alpha);
        blendPixel(cx - y, cy + x, color, alpha);
        blendPixel(cx - x, cy + y, color, alpha);
        blendPixel(cx - x, cy - y, color, alpha);
        blendPixel(cx - y, cy - x, color, alpha);
        blendPixel(cx + y, cy - x, color, alpha);
        blendPixel(cx + x, cy - y, color, alpha);
        ++y;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            --x;
            err += 2 * (y - x) + 1;
        }
    }
}

void Canvas::filledCircle(int cx, int cy, int radius, uint16_t color,
                          float alpha) {
    if (radius < 0) return;
    const int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy <= r2) {
                blendPixel(cx + dx, cy + dy, color, alpha);
            }
        }
    }
}

}  // namespace tn
