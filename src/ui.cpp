#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tn {

namespace {

constexpr int kW = 320;
constexpr int kH = 170;
constexpr int kTopH = 18;
constexpr int kBottomY = 152;
constexpr int kPanelX = 190;
constexpr float kPi = 3.14159265358979323846f;

constexpr uint16_t kBgTop = rgb565(2, 7, 10);
constexpr uint16_t kBgBot = rgb565(5, 16, 20);
constexpr uint16_t kPanel = rgb565(5, 14, 18);
constexpr uint16_t kPanelHi = rgb565(8, 23, 28);
constexpr uint16_t kTopBar = rgb565(4, 12, 16);
constexpr uint16_t kBottomBar = rgb565(4, 12, 16);
constexpr uint16_t kGridDim = rgb565(10, 43, 43);
constexpr uint16_t kGrid = rgb565(19, 86, 80);
constexpr uint16_t kGridBright = rgb565(42, 133, 121);
constexpr uint16_t kAccent = rgb565(84, 245, 220);
constexpr uint16_t kAccentHi = rgb565(190, 255, 246);
constexpr uint16_t kGreen = rgb565(96, 255, 170);
constexpr uint16_t kAmber = rgb565(255, 193, 77);
constexpr uint16_t kRed = rgb565(255, 86, 76);
constexpr uint16_t kText = rgb565(220, 250, 244);
constexpr uint16_t kDim = rgb565(112, 160, 156);
constexpr uint16_t kDim2 = rgb565(62, 102, 100);
constexpr uint16_t kWhite = rgb565(245, 255, 252);

int textWidth(const TtfText& font, const std::string& s) {
    return font.valid() ? font.textWidth(s.c_str())
                        : static_cast<int>(s.size()) * 5;
}

void drawText(Canvas& c, const TtfText& font, int x, int baseline,
              const std::string& s, uint16_t color, uint8_t alpha = 255) {
    if (font.valid()) font.draw(c, x, baseline, s.c_str(), color, alpha);
}

void drawTextRight(Canvas& c, const TtfText& font, int right, int baseline,
                   const std::string& s, uint16_t color, uint8_t alpha = 255) {
    drawText(c, font, right - textWidth(font, s), baseline, s, color, alpha);
}

void drawTextCenter(Canvas& c, const TtfText& font, int center, int baseline,
                    const std::string& s, uint16_t color, uint8_t alpha = 255) {
    drawText(c, font, center - textWidth(font, s) / 2, baseline, s, color,
             alpha);
}

struct ColorStop {
    float t;
    uint8_t r, g, b;
};

uint16_t colorAt(const ColorStop* stops, int n, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t <= stops[0].t) return rgb565(stops[0].r, stops[0].g, stops[0].b);
    for (int i = 1; i < n; ++i) {
        if (t <= stops[i].t) {
            const float u =
                (t - stops[i - 1].t) / std::max(1e-5f, stops[i].t - stops[i - 1].t);
            const int r = static_cast<int>(stops[i - 1].r +
                                           (stops[i].r - stops[i - 1].r) * u);
            const int g = static_cast<int>(stops[i - 1].g +
                                           (stops[i].g - stops[i - 1].g) * u);
            const int b = static_cast<int>(stops[i - 1].b +
                                           (stops[i].b - stops[i - 1].b) * u);
            return rgb565(r, g, b);
        }
    }
    return rgb565(stops[n - 1].r, stops[n - 1].g, stops[n - 1].b);
}

const char* const kMediumNames[] = {
    "IBMPlexMono-Medium.ttf", "IBMPlexMono-Regular.ttf", "DejaVuSansMono.ttf",
};
const char* const kBoldNames[] = {
    "IBMPlexMono-SemiBold.ttf", "IBMPlexMono-Bold.ttf",
    "DejaVuSansMono-Bold.ttf",
};

bool loadFont(TtfText& font, const std::vector<std::string>& dirs,
              const char* const* names, size_t names_count, int px) {
    for (const std::string& dir : dirs) {
        for (size_t i = 0; i < names_count; ++i) {
            const std::string path = dir + "/" + names[i];
            if (font.load(path.c_str(), px)) return true;
        }
    }
    return false;
}

}  // namespace

ThermoUI::ThermoUI() {
    buildTaps();
    buildPalettes();
    temp_normal_.resize(176 * 132);
    temp_full_.resize(224 * 168);
}

const char* ThermoUI::paletteName(int index) {
    static const char* const names[] = {"IRON", "INFERNO", "RAINBOW", "WHITE"};
    return names[(index % 4 + 4) % 4];
}

int ThermoUI::paletteCount() { return 4; }

bool ThermoUI::loadFonts(const std::vector<std::string>& dirs) {
    bool ok = true;
    ok &= loadFont(font_small_, dirs, kMediumNames,
                   sizeof(kMediumNames) / sizeof(kMediumNames[0]), 8);
    ok &= loadFont(font_body_, dirs, kMediumNames,
                   sizeof(kMediumNames) / sizeof(kMediumNames[0]), 9);
    ok &= loadFont(font_bold9_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 9);
    ok &= loadFont(font_bold10_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 10);
    ok &= loadFont(font_title_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 11);
    ok &= loadFont(font_big_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 26);
    if (!ok) {
        std::fprintf(stderr, "thermonano: one or more fonts failed to load\n");
    }
    return ok;
}

void ThermoUI::buildTaps() {
    auto build = [](std::vector<Tap>& out, int out_size, int src_size) {
        out.resize(static_cast<size_t>(out_size));
        for (int p = 0; p < out_size; ++p) {
            const float s =
                (static_cast<float>(p) + 0.5f) * static_cast<float>(src_size) /
                    static_cast<float>(out_size) -
                0.5f;
            const int i0 = static_cast<int>(std::floor(s));
            const float t = s - static_cast<float>(i0);
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float w[4] = {
                -0.5f * t + t2 - 0.5f * t3,
                1.0f - 2.5f * t2 + 1.5f * t3,
                0.5f * t + 2.0f * t2 - 1.5f * t3,
                -0.5f * t2 + 0.5f * t3,
            };
            Tap tap;
            for (int k = 0; k < 4; ++k) {
                tap.idx[k] = std::clamp(i0 + k - 1, 0, src_size - 1);
                tap.w[k] = w[k];
            }
            out[static_cast<size_t>(p)] = tap;
        }
    };
    build(x_taps_normal_, 176, kCols);
    build(y_taps_normal_, 132, kRows);
    build(x_taps_full_, 224, kCols);
    build(y_taps_full_, 168, kRows);
}

void ThermoUI::buildPalettes() {
    static const ColorStop iron[] = {
        {0.00f, 0, 0, 0},     {0.12f, 30, 0, 50},   {0.28f, 95, 10, 80},
        {0.45f, 165, 25, 55}, {0.62f, 225, 70, 10}, {0.80f, 255, 165, 0},
        {0.92f, 255, 232, 90}, {1.00f, 255, 255, 235},
    };
    static const ColorStop inferno[] = {
        {0.00f, 0, 0, 4},     {0.14f, 40, 11, 84},  {0.30f, 101, 21, 110},
        {0.46f, 159, 42, 99}, {0.62f, 212, 72, 66}, {0.78f, 245, 125, 21},
        {0.90f, 250, 193, 39}, {1.00f, 252, 255, 164},
    };
    static const ColorStop rainbow[] = {
        {0.00f, 0, 0, 90},    {0.16f, 0, 70, 255},  {0.34f, 0, 220, 230},
        {0.52f, 0, 240, 80},  {0.68f, 255, 240, 0}, {0.84f, 255, 110, 0},
        {1.00f, 255, 30, 20},
    };
    static const ColorStop white[] = {
        {0.00f, 0, 0, 0},     {0.55f, 140, 140, 140},
        {0.86f, 238, 238, 230}, {1.00f, 255, 255, 245},
    };
    for (int i = 0; i < 256; ++i) {
        const float t = static_cast<float>(i) / 255.0f;
        palette_lut_[0][i] =
            colorAt(iron, sizeof(iron) / sizeof(iron[0]), t);
        palette_lut_[1][i] =
            colorAt(inferno, sizeof(inferno) / sizeof(inferno[0]), t);
        palette_lut_[2][i] =
            colorAt(rainbow, sizeof(rainbow) / sizeof(rainbow[0]), t);
        palette_lut_[3][i] =
            colorAt(white, sizeof(white) / sizeof(white[0]), t);
    }
}

void ThermoUI::drawThermalView(Canvas& canvas, const UiState& s, int x, int y,
                               int w, int h, bool full) {
    const auto& xt = full ? x_taps_full_ : x_taps_normal_;
    const auto& yt = full ? y_taps_full_ : y_taps_normal_;
    const uint16_t* lut = palette_lut_[std::clamp(s.palette, 0, 3)];
    const float span = std::max(0.1f, s.range_hi - s.range_lo);
    const float inv_span = 1.0f / span;
    std::vector<float>& buf = full ? temp_full_ : temp_normal_;
    if (static_cast<int>(buf.size()) < w * h) buf.resize(static_cast<size_t>(w) * h);

    // Pass 1: Catmull-Rom bicubic upscale of the 32x24 temperature field.
    for (int py = 0; py < h; ++py) {
        const Tap& ty = yt[static_cast<size_t>(py)];
        float* orow = buf.data() + static_cast<size_t>(py) * w;
        for (int px = 0; px < w; ++px) {
            const Tap& tx = xt[static_cast<size_t>(px)];
            float v = 0.0f;
            for (int j = 0; j < 4; ++j) {
                const int by = ty.idx[j];
                const float wy = ty.w[j];
                const float* src = s.frame + by * kCols;
                for (int i = 0; i < 4; ++i) {
                    v += wy * tx.w[i] * src[tx.idx[i]];
                }
            }
            orow[px] = v;
        }
    }

    // Pass 2: high-resolution unsharp sharpen (helps finger/hand contours
    // look crisp and smooth after bicubic upscaling), then palette map.
    const bool sharpen =
        (s.mode == DiffMode::DiffPlus || s.mode == DiffMode::Edge);
    uint16_t* fb = canvas.data();
    const int stride = canvas.width();
    for (int py = 0; py < h; ++py) {
        uint16_t* dst = fb + static_cast<size_t>(y + py) * stride + x;
        const int ym = std::max(0, py - 1);
        const int yp = std::min(h - 1, py + 1);
        for (int px = 0; px < w; ++px) {
            float v = buf[static_cast<size_t>(py) * w + px];
            if (sharpen) {
                const int xm = std::max(0, px - 1);
                const int xp = std::min(w - 1, px + 1);
                const float sum =
                    buf[static_cast<size_t>(ym) * w + xm] +
                    buf[static_cast<size_t>(ym) * w + px] +
                    buf[static_cast<size_t>(ym) * w + xp] +
                    buf[static_cast<size_t>(py) * w + xm] +
                    buf[static_cast<size_t>(py) * w + px] +
                    buf[static_cast<size_t>(py) * w + xp] +
                    buf[static_cast<size_t>(yp) * w + xm] +
                    buf[static_cast<size_t>(yp) * w + px] +
                    buf[static_cast<size_t>(yp) * w + xp];
                float delta = (v - sum / 9.0f) * 0.42f;
                delta = std::clamp(delta, -1.5f, 1.5f);
                v += delta;
            }
            const float t = std::clamp((v - s.range_lo) * inv_span, 0.0f, 1.0f);
            const int idx = static_cast<int>(std::lround(t * 255.0f));
            dst[px] = lut[idx];
        }
    }
}

void ThermoUI::drawMarkers(Canvas& canvas, const UiState& s, int x, int y,
                           int w, int h) const {
    if (!s.sensor_ready || !s.full_ready) return;
    // Crosshair at the frame centre.
    const int cx = x + w / 2;
    const int cy = y + h / 2;
    canvas.blendLine(cx - 7, cy, cx - 2, cy, kWhite, 0.8f, 0.8f);
    canvas.blendLine(cx + 2, cy, cx + 7, cy, kWhite, 0.8f, 0.8f);
    canvas.blendLine(cx, cy - 7, cx, cy - 2, kWhite, 0.8f, 0.8f);
    canvas.blendLine(cx, cy + 2, cx, cy + 7, kWhite, 0.8f, 0.8f);
    canvas.blendPixel(cx, cy, kWhite, 0.95f);

    int max_px =
        x + static_cast<int>((s.max_x + 0.5f) * static_cast<float>(w) / kCols);
    int max_py =
        y + static_cast<int>((s.max_y + 0.5f) * static_cast<float>(h) / kRows);
    int min_px =
        x + static_cast<int>((s.min_x + 0.5f) * static_cast<float>(w) / kCols);
    int min_py =
        y + static_cast<int>((s.min_y + 0.5f) * static_cast<float>(h) / kRows);
    max_px = std::clamp(max_px, x + 6, x + w - 7);
    max_py = std::clamp(max_py, y + 6, y + h - 7);
    min_px = std::clamp(min_px, x + 6, x + w - 7);
    min_py = std::clamp(min_py, y + 6, y + h - 7);

    canvas.blendRing(max_px, max_py, 5, kAmber, 0.95f);
    canvas.blendRing(max_px, max_py, 6, kAmber, 0.35f);
    canvas.blendPixel(max_px, max_py, kWhite, 0.95f);
    canvas.blendRing(min_px, min_py, 5, kAccent, 0.90f);
    canvas.blendPixel(min_px, min_py, kAccentHi, 0.95f);

    // Dynamic max/min temperature labels next to their markers.
    char htext[24];
    char ltext[24];
    std::snprintf(htext, sizeof(htext), "%.1f°C", s.max_c);
    std::snprintf(ltext, sizeof(ltext), "%.1f°C", s.min_c);
    const int hlw = textWidth(font_small_, htext);
    const int llw = textWidth(font_small_, ltext);

    struct Box {
        int x, y, w, h;
    };
    auto overlaps = [](const Box& a, const Box& b) {
        return a.x < b.x + b.w && a.x + a.w > b.x && a.y < b.y + b.h &&
               a.y + a.h > b.y;
    };
    auto boxAt = [](int lx, int ly, int lw) {
        return Box{lx - 2, ly - 8, lw + 4, 11};
    };
    auto place = [&](int px, int py, int lw, bool prefer_above,
                     const Box* avoid, int& out_x, int& out_y) -> bool {
        for (int i = 0; i < 2; ++i) {
            const bool above = (i == 0) ? prefer_above : !prefer_above;
            const int ly = above ? py - 10 : py + 17;
            int lx = px - lw / 2;
            lx = std::clamp(lx, x + 2, x + w - lw - 2);
            const int cly = std::clamp(ly, y + 9, y + h - 4);
            const Box b = boxAt(lx, cly, lw);
            if (avoid != nullptr && overlaps(b, *avoid)) continue;
            out_x = lx;
            out_y = cly;
            return true;
        }
        return false;
    };
    auto drawLabel = [&](int lx, int ly, int lw, const char* text,
                         uint16_t color) {
        canvas.blendRect(lx - 2, ly - 8, lw + 4, 11, kBgTop, 0.78f);
        canvas.hline(lx - 2, lx + lw + 1, ly + 3, color);
        drawText(canvas, font_small_, lx, ly, text, color);
    };

    int hx = max_px, hy = max_py;
    bool hot_ok = place(max_px, max_py, hlw, true, nullptr, hx, hy);
    Box hot_box = boxAt(hx, hy, hlw);
    if (hot_ok) drawLabel(hx, hy, hlw, htext, kAmber);

    int lx = min_px, ly = min_py;
    bool cold_ok = place(min_px, min_py, llw, false, &hot_box, lx, ly);
    if (!cold_ok) {
        lx = std::clamp(min_px - llw / 2, x + 2, x + w - llw - 2);
        ly = std::clamp(min_py + 17, y + 9, y + h - 4);
    }
    drawLabel(lx, ly, llw, ltext, kAccent);
}

void ThermoUI::drawHelp(Canvas& canvas, const UiState& s) const {
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) canvas.blendPixel(x, y, 0x0000, 0.62f);
    }
    const int x = 12;
    const int y = 18;
    const int w = 296;
    const int h = 134;
    canvas.fillRect(x, y, w, h, kPanelHi);
    canvas.hline(x, x + w - 1, y, kGridBright);
    canvas.hline(x, x + w - 1, y + h - 1, kGridBright);
    canvas.vline(x, y, y + h - 1, kGridBright);
    canvas.vline(x + w - 1, y, y + h - 1, kGridBright);
    canvas.hline(x + 1, x + w - 2, y + 1, kAccent);
    canvas.hline(x + 1, x + w - 2, y + 2, kAccent);

    drawText(canvas, font_bold10_, x + 12, y + 17, "CONTROLS", kAccent);
    drawTextRight(canvas, font_small_, x + w - 12, y + 16, "THERMO NANO",
                  kDim);
    canvas.hline(x + 12, x + w - 13, y + 22, kGrid);

    struct Row {
        const char* key;
        const char* action;
    };
    static const Row rows[] = {
        {"H", "TOGGLE HELP"},
        {"D", "CYCLE DIFF FILTER"},
        {"N", "CYCLE THERMAL PALETTE"},
        {"A", "TOGGLE AUTO / HOLD RANGE"},
        {"X", "FLIP LEFT / RIGHT"},
        {"F", "FREEZE / UNFREEZE FRAME"},
        {"M", "TOGGLE FULLSCREEN VIEW"},
        {"ESC", "SHORT HELP / HOLD EXIT"},
    };
    int baseline = y + 33;
    for (const Row& row : rows) {
        drawText(canvas, font_bold9_, x + 12, baseline, row.key, kAmber);
        drawText(canvas, font_body_, x + 70, baseline, row.action, kText);
        baseline += 10;
    }
    canvas.hline(x + 12, x + w - 13, y + 106, kGridDim);
    drawText(canvas, font_small_, x + 12, y + 119,
             "DIFF+ : TEMPORAL DIFF + MEDIAN + BILATERAL + SOBEL", kAccent,
             230);
    drawText(canvas, font_small_, x + 12, y + 129,
             "DIFF : TEMP+MEDIAN  EDGE : BILATERAL+SOBEL  RAW : OFF", kDim);
    (void)s;
}

void ThermoUI::drawNoSensor(Canvas& canvas, const UiState& s) {
    const int x = 24;
    const int y = 40;
    const int w = 272;
    const int h = 88;
    canvas.fillRect(x, y, w, h, kPanel);
    canvas.hline(x, x + w - 1, y, kRed);
    canvas.hline(x, x + w - 1, y + h - 1, kRed);
    canvas.vline(x, y, y + h - 1, kRed);
    canvas.vline(x + w - 1, y, y + h - 1, kRed);
    drawTextCenter(canvas, font_title_, kW / 2, y + 22,
                   "MLX90640 NOT DETECTED", kAmber);
    drawTextCenter(canvas, font_small_, kW / 2, y + 41,
                   "CHECK ext_5v_out  /  I2C-1 @ 0x33", kText);
    std::string err = s.sensor_error.empty() ? "retrying..." : s.sensor_error;
    drawTextCenter(canvas, font_small_, kW / 2, y + 56, err, kDim, 220);
    drawTextCenter(canvas, font_small_, kW / 2, y + 72,
                   "RETRYING EVERY SECOND", kDim2);
}

void ThermoUI::render(Canvas& canvas, const UiState& s) {
    // Graphite background.
    for (int y = 0; y < kH; ++y) {
        const float t = static_cast<float>(y) / static_cast<float>(kH - 1);
        canvas.hline(0, kW - 1, y, mix565(kBgTop, kBgBot, t));
    }
    for (int x = 0; x < kW; x += 16) {
        for (int y = 0; y < kH; ++y) canvas.blendPixel(x, y, kGridDim, 0.18f);
    }
    for (int y = 0; y < kH; y += 16) {
        for (int x = 0; x < kW; ++x) canvas.blendPixel(x, y, kGridDim, 0.18f);
    }
    for (int y = 1; y < kH; y += 2) {
        for (int x = 0; x < kW; ++x) canvas.blendPixel(x, y, 0x0000, 0.05f);
    }

    if (s.fullscreen) {
        // Full-screen thermal view: 4:3 image at 224x168, side margins are HUD.
        canvas.fillRect(0, 0, kW, kH, kBgTop);
        drawThermalView(canvas, s, 48, 1, 224, 168, true);
        drawMarkers(canvas, s, 48, 1, 224, 168);

        // Left HUD column.
        drawText(canvas, font_small_, 3, 15, "CENTER", kDim);
        char buf[32];
        if (s.sensor_ready) {
            std::snprintf(buf, sizeof(buf), "%.1f", s.center_c);
            drawText(canvas, font_title_, 3, 30, buf, kWhite);
            drawText(canvas, font_small_, 3, 41, "°C", kDim);
            canvas.hline(3, 44, 46, kGridDim);
            drawText(canvas, font_small_, 3, 58, "MAX", kDim);
            std::snprintf(buf, sizeof(buf), "%.1f", s.max_c);
            drawText(canvas, font_bold9_, 3, 68, buf, kAmber);
            drawText(canvas, font_small_, 3, 79, "MIN", kDim);
            std::snprintf(buf, sizeof(buf), "%.1f", s.min_c);
            drawText(canvas, font_bold9_, 3, 89, buf, kAccent);
            drawText(canvas, font_small_, 3, 101, "AVG", kDim);
            std::snprintf(buf, sizeof(buf), "%.1f", s.avg_c);
            drawText(canvas, font_bold9_, 3, 111, buf, kText);
            canvas.hline(3, 44, 118, kGridDim);
            drawText(canvas, font_bold9_, 3, 131,
                     s.freeze ? "FROZEN" : (s.auto_range ? "AUTO" : "HOLD"),
                     s.freeze ? kAmber : kAccent);
            std::snprintf(buf, sizeof(buf), "FPS %.1f", s.fps);
            drawText(canvas, font_small_, 3, 143, buf, kDim);
        } else {
            drawText(canvas, font_small_, 3, 58, "NO", kRed);
            drawText(canvas, font_small_, 3, 68, "SENSOR", kRed);
        }

        // Right HUD column.
        drawText(canvas, font_bold9_, 275, 15, diffModeName(s.mode), kAccent);
        drawText(canvas, font_small_, 275, 26, paletteName(s.palette), kDim);
        drawTextRight(canvas, font_small_, 309, 37, "HI", kAmber);
        drawTextRight(canvas, font_small_, 309, 149, "LO", kAccent);
        canvas.hline(310, 315, 39, kGridDim);
        canvas.hline(310, 315, 138, kGridDim);
        canvas.vline(311, 40, 137, kGridDim);
        canvas.vline(314, 40, 137, kGridDim);
        for (int yy = 40; yy <= 137; ++yy) {
            const float t = 1.0f - static_cast<float>(yy - 40) / 97.0f;
            const int idx = static_cast<int>(std::lround(t * 255.0f));
            const uint16_t c = palette_lut_[std::clamp(s.palette, 0, 3)][idx];
            canvas.pixel(312, yy, c);
            canvas.pixel(313, yy, c);
        }
        drawText(canvas, font_small_, 275, 161, "M FULL", kDim2);
        if (s.help) drawHelp(canvas, s);
        return;
    }

    // ---------------- Normal layout ----------------
    canvas.fillRect(0, 0, kW, kTopH, kTopBar);
    canvas.fillRect(0, kBottomY, kW, kH - kBottomY, kBottomBar);
    canvas.fillRect(kPanelX, kTopH, kW - kPanelX, kBottomY - kTopH, kPanel);
    canvas.hline(0, kW - 1, kTopH, kGridDim);
    canvas.hline(0, kW - 1, kBottomY - 1, kGridDim);
    canvas.hline(0, 46, kTopH, kAccent);
    canvas.vline(kPanelX - 1, kTopH + 1, kBottomY - 1, kGridDim);
    canvas.vline(kPanelX - 1, kTopH + 1, 37, kAccent);

    // Brand mark (thermal target).
    canvas.ring(11, 9, 4, kAccent);
    canvas.pixel(11, 8, kAmber);
    canvas.pixel(11, 9, kWhite);
    canvas.pixel(11, 10, kAmber);
    drawText(canvas, font_title_, 20, 13, "THERMO NANO", kWhite);
    const int title_w = textWidth(font_title_, "THERMO NANO");
    drawText(canvas, font_small_, 20 + title_w + 5, 12, "// MLX90640", kDim);

    // Top-right sensor, rate, battery and clock.
    const uint16_t link_color = s.sensor_ready ? kGreen : kRed;
    canvas.filledCircle(166, 9, 2, link_color, 0.85f);
    canvas.pixel(166, 9, kWhite);
    drawText(canvas, font_small_, 173, 13, "0x33",
             s.sensor_ready ? kDim : kRed);
    char buf[64];
    if (s.sensor_ready && s.fps > 0.05f) {
        std::snprintf(buf, sizeof(buf), "%.1fHz", s.fps);
    } else {
        std::snprintf(buf, sizeof(buf), "--Hz");
    }
    drawText(canvas, font_small_, 200, 13, buf, s.sensor_ready ? kDim : kDim2);

    const std::string clock = s.clock;
    const int clock_w = textWidth(font_small_, clock);
    const int clock_x = 316 - clock_w;
    drawText(canvas, font_small_, clock_x, 13, clock, kText, 225);
    const std::string pct =
        s.battery >= 0 ? std::to_string(s.battery) + "%" : "--";
    const int pct_w = textWidth(font_small_, pct);
    const int pct_x = clock_x - 6 - pct_w;
    const uint16_t bcol =
        s.battery >= 0
            ? (s.battery <= 15 ? kRed : (s.battery <= 30 ? kAmber : kGreen))
            : kDim2;
    drawText(canvas, font_small_, pct_x, 13, pct, bcol);
    const int icon_x = pct_x - 4 - 13;
    const int by = 4;
    canvas.hline(icon_x + 1, icon_x + 10, by, kDim);
    canvas.hline(icon_x + 1, icon_x + 10, by + 6, kDim);
    canvas.vline(icon_x, by + 1, by + 5, kDim);
    canvas.vline(icon_x + 11, by + 1, by + 5, kDim);
    canvas.fillRect(icon_x + 12, by + 2, 1, 3, kDim);
    if (s.battery >= 0) {
        const int fill = std::clamp(s.battery, 0, 100) * 9 / 100;
        if (fill > 0) canvas.fillRect(icon_x + 1, by + 1, fill, 5, bcol);
    }

    // Thermal image frame.
    const int ix = 4;
    const int iy = 19;
    const int iw = 176;
    const int ih = 132;
    canvas.fillRect(ix - 1, iy - 1, iw + 2, ih + 2, kPanel);
    if (s.sensor_ready && s.full_ready) {
        drawThermalView(canvas, s, ix, iy, iw, ih, false);
        drawMarkers(canvas, s, ix, iy, iw, ih);
    } else {
        canvas.fillRect(ix, iy, iw, ih, kBgTop);
        for (int yy = iy; yy < iy + ih; yy += 4) {
            for (int xx = ix; xx < ix + iw; xx += 4) {
                canvas.pixel(xx, yy, kGridDim);
            }
        }
        drawTextCenter(canvas, font_small_, ix + iw / 2, iy + ih / 2,
                       s.sensor_ready ? "CALIBRATING" : "NO SENSOR",
                       s.sensor_ready ? kAmber : kRed);
    }
    // Corner brackets.
    auto corner = [&](int x0, int y0, int sx, int sy) {
        canvas.blendLine(x0, y0, x0 + sx * 7, y0, kAccent, 0.85f, 0.85f);
        canvas.blendLine(x0, y0, x0, y0 + sy * 7, kAccent, 0.85f, 0.85f);
    };
    corner(ix, iy, 1, 1);
    corner(ix + iw - 1, iy, -1, 1);
    corner(ix, iy + ih - 1, 1, -1);
    corner(ix + iw - 1, iy + ih - 1, -1, -1);

    if (!s.sensor_ready) {
        drawNoSensor(canvas, s);
    }

    // Right telemetry panel.
    const int xl = 195;
    const int xr = 314;
    drawText(canvas, font_body_, xl, 31, "THERMAL", kAccent);
    const char* live = !s.sensor_ready
                           ? "NO SENSOR"
                           : (s.freeze ? "FROZEN"
                                       : (!s.full_ready ? "WAIT" : "LIVE"));
    const uint16_t live_col =
        !s.sensor_ready ? kRed : (s.freeze ? kAmber : kGreen);
    drawTextRight(canvas, font_small_, xr, 31, live, live_col);
    canvas.hline(194, 314, 35, kGridDim);

    drawText(canvas, font_small_, xl, 45, "CENTER", kDim);
    drawTextRight(canvas, font_small_, xr, 45,
                  s.auto_range ? "AUTO" : "HOLD",
                  s.auto_range ? kAccent : kAmber);
    if (s.sensor_ready) {
        std::snprintf(buf, sizeof(buf), "%.1f", s.center_c);
        drawText(canvas, font_big_, xl, 69, buf, kWhite);
        const int bw = textWidth(font_big_, buf);
        drawText(canvas, font_bold10_, xl + bw + 3, 69, "°C", kDim);
    } else {
        drawText(canvas, font_big_, xl, 69, "--", kDim2);
    }
    canvas.hline(194, 314, 76, kGridDim);

    auto row = [&](int baseline, const char* label, const char* value,
                   uint16_t color) {
        drawText(canvas, font_small_, xl, baseline, label, kDim);
        drawTextRight(canvas, font_bold9_, xr, baseline, value, color);
    };
    if (s.sensor_ready) {
        std::snprintf(buf, sizeof(buf), "%.1f°C", s.max_c);
        row(87, "MAX", buf, kAmber);
        std::snprintf(buf, sizeof(buf), "%.1f°C", s.min_c);
        row(97, "MIN", buf, kAccent);
        std::snprintf(buf, sizeof(buf), "%.1f°C", s.avg_c);
        row(107, "AVG", buf, kText);
    } else {
        row(87, "MAX", "--", kDim2);
        row(97, "MIN", "--", kDim2);
        row(107, "AVG", "--", kDim2);
    }
    canvas.hline(194, 314, 112, kGridDim);

    row(121, "FILTER", diffModeName(s.mode), kAccent);
    row(131, "PALETTE", paletteName(s.palette), kText);
    if (s.sensor_ready) {
        std::snprintf(buf, sizeof(buf), "TA %.1f°C  VDD %.2fV", s.ambient_c,
                      s.vdd);
        drawText(canvas, font_small_, xl, 140, buf, kDim);
        std::snprintf(buf, sizeof(buf), "FPS %.1f  dT %.2f°C", s.fps,
                      s.frame_delta);
        drawText(canvas, font_small_, xl, 148, buf, kDim2);
    } else {
        drawText(canvas, font_small_, xl, 140, "WAITING FOR I2C", kDim2);
    }

    // Bottom hints.
    drawText(canvas, font_small_, 5, 165,
             "H HELP  D FILTER  N PAL  A RANGE  F FREEZE  M FULL  ESC EXIT",
             kDim2);

    if (s.help) drawHelp(canvas, s);
}

}  // namespace tn
