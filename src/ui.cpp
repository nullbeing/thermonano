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

// Fusion field-of-view alignment, calibrated from real Cardputer Zero
// screenshots with the 110x75 deg MLX90640 and the IMX219 preview. The crop
// fraction selects the central part of the thermal array and the offsets nudge
// its optical centre (source pixels). The visible frame can then be fine-tuned
// live with J/L (X), I/K (Y) and U/O (zoom).
constexpr float kFusionCropX = 0.79f;
constexpr float kFusionCropY = 0.74f;
constexpr float kFusionOffsetX = -0.87f;
constexpr float kFusionOffsetY = 0.60f;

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
constexpr uint16_t kText = rgb565(232, 252, 248);
constexpr uint16_t kDim = rgb565(164, 212, 206);
constexpr uint16_t kDim2 = rgb565(126, 172, 168);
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

void drawTextOutline(Canvas& c, const TtfText& font, int x, int baseline,
                     const std::string& s, uint16_t color,
                     uint16_t outline = kBgTop) {
    static const int dx[8] = {-1, 1, 0, 0, -1, 1, -1, 1};
    static const int dy[8] = {0, 0, -1, 1, -1, -1, 1, 1};
    for (int i = 0; i < 8; ++i) {
        drawText(c, font, x + dx[i], baseline + dy[i], s, outline, 235);
    }
    drawText(c, font, x, baseline, s, color, 255);
}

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

inline void decode565(uint16_t p, int& r, int& g, int& b) {
    r = ((p >> 11) & 0x1F) * 255 / 31;
    g = ((p >> 5) & 0x3F) * 255 / 63;
    b = (p & 0x1F) * 255 / 31;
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
    static const char* const names[] = {
        "IRON",   "WHITE",   "RAINBOW",  "INFERNO",
        "HOTIRON", "RAINBOW1", "RAINBOW2", "ARCTIC",
    };
    return names[(index % paletteCount() + paletteCount()) % paletteCount()];
}

int ThermoUI::paletteCount() { return 8; }

bool ThermoUI::loadFonts(const std::vector<std::string>& dirs) {
    bool ok = true;
    ok &= loadFont(font_small_, dirs, kMediumNames,
                   sizeof(kMediumNames) / sizeof(kMediumNames[0]), 9);
    ok &= loadFont(font_body_, dirs, kMediumNames,
                   sizeof(kMediumNames) / sizeof(kMediumNames[0]), 10);
    ok &= loadFont(font_bold9_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 10);
    ok &= loadFont(font_bold10_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 10);
    ok &= loadFont(font_title_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 12);
    ok &= loadFont(font_big_, dirs, kBoldNames,
                   sizeof(kBoldNames) / sizeof(kBoldNames[0]), 28);
    if (!ok) {
        std::fprintf(stderr, "thermonano: one or more fonts failed to load\n");
    }
    return ok;
}

void ThermoUI::buildTaps() {
    auto build = [](std::vector<Tap>& out, int out_size, int src_size,
                    float fraction, float offset) {
        out.resize(static_cast<size_t>(out_size));
        const float center =
            (static_cast<float>(src_size) - 1.0f) * 0.5f + offset;
        const float span = static_cast<float>(src_size) * fraction;
        for (int p = 0; p < out_size; ++p) {
            const float s =
                center + ((static_cast<float>(p) + 0.5f) /
                              static_cast<float>(out_size) -
                          0.5f) *
                             span;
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
    build(x_taps_normal_, 176, kCols, 1.0f, 0.0f);
    build(y_taps_normal_, 132, kRows, 1.0f, 0.0f);
    build(x_taps_full_, 224, kCols, 1.0f, 0.0f);
    build(y_taps_full_, 168, kRows, 1.0f, 0.0f);
    build(x_taps_fusion_normal_, 176, kCols, kFusionCropX, kFusionOffsetX);
    build(y_taps_fusion_normal_, 132, kRows, kFusionCropY, kFusionOffsetY);
    build(x_taps_fusion_full_, 224, kCols, kFusionCropX, kFusionOffsetX);
    build(y_taps_fusion_full_, 168, kRows, kFusionCropY, kFusionOffsetY);
}

void ThermoUI::buildPalettes() {
    // 0: IRON / 铁红 — classic ironbow, deep red to orange/yellow/white.
    static const ColorStop iron[] = {
        {0.00f, 0, 0, 0},       {0.15f, 35, 0, 0},
        {0.32f, 105, 5, 0},     {0.50f, 180, 15, 0},
        {0.67f, 240, 60, 0},    {0.82f, 255, 140, 0},
        {0.92f, 255, 220, 40},  {1.00f, 255, 255, 230},
    };
    // 1: WHITE / 白热 — black through grey to pure white.
    static const ColorStop white[] = {
        {0.00f, 0, 0, 0},       {0.18f, 28, 28, 32},
        {0.40f, 92, 94, 100},   {0.62f, 155, 158, 162},
        {0.82f, 218, 220, 218}, {1.00f, 255, 255, 250},
    };
    // 2: RAINBOW / 彩虹 — blue, cyan, green, yellow, red.
    static const ColorStop rainbow[] = {
        {0.00f, 0, 0, 80},      {0.14f, 0, 0, 255},
        {0.30f, 0, 180, 255},   {0.46f, 0, 255, 120},
        {0.62f, 180, 255, 0},   {0.78f, 255, 220, 0},
        {0.90f, 255, 90, 0},    {1.00f, 255, 0, 0},
    };
    // 3: INFERNO / 熔岩 — black-purple-red-orange-yellow-white.
    static const ColorStop inferno[] = {
        {0.00f, 0, 0, 4},       {0.14f, 40, 11, 84},
        {0.30f, 101, 21, 110},  {0.46f, 159, 42, 99},
        {0.62f, 212, 72, 66},   {0.78f, 245, 125, 21},
        {0.90f, 250, 193, 39},  {1.00f, 252, 255, 164},
    };
    // 4: HOTIRON / 铁水色 — inverted grey base with a purple/orange fire
    // gradient for warm objects (reference thermal_theme.jpg palette).
    static const ColorStop hot_iron[] = {
        {0.00000f, 239, 239, 240}, {0.03125f, 229, 229, 231},
        {0.06250f, 210, 210, 212}, {0.09375f, 196, 196, 198},
        {0.12500f, 183, 183, 185}, {0.15625f, 166, 166, 168},
        {0.18750f, 151, 151, 153}, {0.21875f, 135, 135, 137},
        {0.25000f, 115, 115, 117}, {0.28125f, 103, 103, 105},
        {0.31250f, 88, 88, 90},    {0.34375f, 70, 70, 72},
        {0.37500f, 56, 56, 58},    {0.40625f, 43, 43, 45},
        {0.43750f, 24, 24, 26},    {0.46875f, 9, 8, 13},
        {0.50000f, 5, 2, 22},      {0.53125f, 16, 2, 64},
        {0.56250f, 36, 3, 109},    {0.59375f, 66, 7, 121},
        {0.62500f, 102, 17, 134},  {0.65625f, 141, 28, 144},
        {0.68750f, 168, 39, 128},  {0.71875f, 189, 52, 102},
        {0.75000f, 206, 71, 73},   {0.78125f, 215, 91, 53},
        {0.81250f, 227, 116, 49},  {0.84375f, 233, 140, 54},
        {0.87500f, 236, 168, 61},  {0.90625f, 243, 191, 69},
        {0.93750f, 248, 218, 84},  {0.96875f, 249, 240, 133},
        {1.00000f, 252, 250, 180},
    };
    // 5: RAINBOW1 / 彩虹 1 — classic FLIR rainbow ending in pale pink/white.
    static const ColorStop rainbow1[] = {
        {0.00000f, 2, 4, 65},      {0.03125f, 1, 4, 69},
        {0.06250f, 3, 25, 93},     {0.09375f, 6, 48, 121},
        {0.12500f, 7, 59, 141},    {0.15625f, 7, 69, 156},
        {0.18750f, 9, 84, 182},    {0.21875f, 10, 95, 194},
        {0.25000f, 12, 109, 207},  {0.28125f, 14, 121, 201},
        {0.31250f, 19, 135, 173},  {0.34375f, 27, 144, 133},
        {0.37500f, 68, 163, 74},   {0.40625f, 102, 178, 44},
        {0.43750f, 141, 192, 28},  {0.46875f, 174, 202, 22},
        {0.50000f, 204, 211, 24},  {0.53125f, 222, 209, 27},
        {0.56250f, 231, 208, 30},  {0.59375f, 239, 197, 33},
        {0.62500f, 244, 181, 38},  {0.65625f, 245, 161, 41},
        {0.68750f, 243, 136, 46},  {0.71875f, 240, 90, 54},
        {0.75000f, 234, 50, 63},   {0.78125f, 231, 35, 69},
        {0.81250f, 230, 34, 81},   {0.84375f, 233, 64, 99},
        {0.87500f, 237, 104, 115}, {0.90625f, 244, 139, 136},
        {0.93750f, 248, 171, 155}, {0.96875f, 250, 208, 184},
        {1.00000f, 253, 231, 209},
    };
    // 6: RAINBOW2 / 彩虹 2 — deep violet-blue-cyan-green-yellow-red,
    // without the white hot tip.
    static const ColorStop rainbow2[] = {
        {0.00000f, 48, 4, 119},    {0.03125f, 34, 2, 126},
        {0.06250f, 15, 2, 130},    {0.09375f, 6, 0, 133},
        {0.12500f, 4, 10, 139},    {0.15625f, 11, 31, 145},
        {0.18750f, 22, 55, 150},   {0.21875f, 31, 77, 152},
        {0.25000f, 43, 100, 158},  {0.28125f, 56, 124, 164},
        {0.31250f, 69, 150, 164},  {0.34375f, 73, 159, 151},
        {0.37500f, 76, 164, 135},  {0.40625f, 78, 169, 119},
        {0.43750f, 81, 174, 103},  {0.46875f, 83, 179, 88},
        {0.50000f, 86, 184, 72},   {0.53125f, 88, 190, 60},
        {0.56250f, 91, 196, 59},   {0.59375f, 96, 200, 59},
        {0.62500f, 108, 204, 61},  {0.65625f, 124, 205, 63},
        {0.68750f, 148, 209, 65},  {0.71875f, 175, 219, 68},
        {0.75000f, 201, 222, 71},  {0.78125f, 219, 215, 72},
        {0.81250f, 218, 188, 62},  {0.84375f, 216, 159, 55},
        {0.87500f, 216, 130, 47},  {0.90625f, 215, 104, 42},
        {0.93750f, 220, 80, 38},   {0.96875f, 216, 58, 33},
        {1.00000f, 215, 51, 31},
    };
    // 7: ARCTIC / 北极 — blue/cyan cold, grey transition, golden/orange
    // warm objects fading to pale yellow/white.
    static const ColorStop arctic[] = {
        {0.00000f, 2, 3, 133},     {0.03125f, 3, 3, 160},
        {0.06250f, 3, 3, 188},     {0.09375f, 4, 4, 218},
        {0.12500f, 7, 34, 230},    {0.15625f, 11, 73, 233},
        {0.18750f, 23, 113, 236},  {0.21875f, 37, 153, 240},
        {0.25000f, 50, 192, 242},  {0.28125f, 63, 232, 244},
        {0.31250f, 73, 234, 235},  {0.34375f, 79, 219, 220},
        {0.37500f, 88, 197, 197},  {0.40625f, 94, 174, 174},
        {0.43750f, 94, 149, 148},  {0.46875f, 96, 125, 126},
        {0.50000f, 99, 102, 102},  {0.53125f, 118, 100, 89},
        {0.56250f, 137, 102, 76},  {0.59375f, 158, 102, 65},
        {0.62500f, 178, 102, 52},  {0.65625f, 199, 103, 39},
        {0.68750f, 218, 104, 27},  {0.71875f, 238, 105, 17},
        {0.75000f, 242, 126, 19},  {0.78125f, 244, 149, 19},
        {0.81250f, 245, 174, 21},  {0.84375f, 248, 200, 24},
        {0.87500f, 249, 219, 42},  {0.90625f, 250, 227, 86},
        {0.93750f, 252, 235, 133}, {0.96875f, 253, 243, 183},
        {1.00000f, 254, 250, 213},
    };
    for (int i = 0; i < 256; ++i) {
        const float t = static_cast<float>(i) / 255.0f;
        palette_lut_[0][i] =
            colorAt(iron, sizeof(iron) / sizeof(iron[0]), t);
        palette_lut_[1][i] =
            colorAt(white, sizeof(white) / sizeof(white[0]), t);
        palette_lut_[2][i] =
            colorAt(rainbow, sizeof(rainbow) / sizeof(rainbow[0]), t);
        palette_lut_[3][i] =
            colorAt(inferno, sizeof(inferno) / sizeof(inferno[0]), t);
        palette_lut_[4][i] =
            colorAt(hot_iron, sizeof(hot_iron) / sizeof(hot_iron[0]), t);
        palette_lut_[5][i] =
            colorAt(rainbow1, sizeof(rainbow1) / sizeof(rainbow1[0]), t);
        palette_lut_[6][i] =
            colorAt(rainbow2, sizeof(rainbow2) / sizeof(rainbow2[0]), t);
        palette_lut_[7][i] =
            colorAt(arctic, sizeof(arctic) / sizeof(arctic[0]), t);
    }
}

void ThermoUI::drawThermalView(Canvas& canvas, const UiState& s, int x, int y,
                               int w, int h, bool full) {
    const bool fusion_mode = s.fusion;
    const auto& xt =
        fusion_mode
            ? (full ? x_taps_fusion_full_ : x_taps_fusion_normal_)
            : (full ? x_taps_full_ : x_taps_normal_);
    const auto& yt =
        fusion_mode
            ? (full ? y_taps_fusion_full_ : y_taps_fusion_normal_)
            : (full ? y_taps_full_ : y_taps_normal_);
    const uint16_t* lut = palette_lut_[std::clamp(s.palette, 0, ThermoUI::paletteCount() - 1)];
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

    // Dual-light fusion: resample the visible camera frame and build a
    // blurred luminance base for crisp detail extraction.
    const bool fusion_ok = fusion_mode && s.visible_rgb != nullptr &&
                           s.visible_w > 0 && s.visible_h > 0;
    if (fusion_ok) {
        const size_t count = static_cast<size_t>(w) * h;
        fusion_rgb_.resize(count);
        fusion_lum_.resize(count);
        fusion_blur_.resize(count);
        const int vw = s.visible_w;
        const int vh = s.visible_h;
        const float zoom =
            static_cast<float>(std::clamp(s.fusion_zoom, 60, 160)) / 100.0f;
        const float disp_cx = static_cast<float>(w) * 0.5f;
        const float disp_cy = static_cast<float>(h) * 0.5f;
        for (int py = 0; py < h; ++py) {
            const float sy_disp =
                disp_cy + (static_cast<float>(py) + 0.5f - disp_cy -
                           static_cast<float>(s.fusion_dy)) /
                              zoom;
            const float fy = std::clamp(sy_disp * vh / h - 0.5f, 0.0f,
                                        static_cast<float>(vh - 1));
            const int y0 = static_cast<int>(std::floor(fy));
            const int y1 = std::min(vh - 1, y0 + 1);
            const float wy = fy - y0;
            for (int px = 0; px < w; ++px) {
                const float sx_disp =
                    disp_cx + (static_cast<float>(px) + 0.5f - disp_cx -
                               static_cast<float>(s.fusion_dx)) /
                                  zoom;
                const float fx = std::clamp(sx_disp * vw / w - 0.5f, 0.0f,
                                            static_cast<float>(vw - 1));
                const int x0 = static_cast<int>(std::floor(fx));
                const int x1 = std::min(vw - 1, x0 + 1);
                const float wx = fx - x0;
                const uint16_t p00 = s.visible_rgb[y0 * vw + x0];
                const uint16_t p10 = s.visible_rgb[y0 * vw + x1];
                const uint16_t p01 = s.visible_rgb[y1 * vw + x0];
                const uint16_t p11 = s.visible_rgb[y1 * vw + x1];
                int r00, g00, b00, r10, g10, b10;
                int r01, g01, b01, r11, g11, b11;
                decode565(p00, r00, g00, b00);
                decode565(p10, r10, g10, b10);
                decode565(p01, r01, g01, b01);
                decode565(p11, r11, g11, b11);
                const float r0 = r00 + (r10 - r00) * wx;
                const float g0 = g00 + (g10 - g00) * wx;
                const float b0 = b00 + (b10 - b00) * wx;
                const float r1 = r01 + (r11 - r01) * wx;
                const float g1 = g01 + (g11 - g01) * wx;
                const float b1 = b01 + (b11 - b01) * wx;
                const int r = static_cast<int>(r0 + (r1 - r0) * wy);
                const int g = static_cast<int>(g0 + (g1 - g0) * wy);
                const int b = static_cast<int>(b0 + (b1 - b0) * wy);
                const size_t i = static_cast<size_t>(py) * w + px;
                fusion_rgb_[i] = rgb565(r, g, b);
                fusion_lum_[i] =
                    0.299f * r + 0.587f * g + 0.114f * b;
            }
        }
        for (int py = 0; py < h; ++py) {
            const int ym = std::max(0, py - 1);
            const int yp = std::min(h - 1, py + 1);
            for (int px = 0; px < w; ++px) {
                const int xm = std::max(0, px - 1);
                const int xp = std::min(w - 1, px + 1);
                const int xs[3] = {xm, px, xp};
                const int ys[3] = {ym, py, yp};
                const int ws[3] = {1, 2, 1};
                float sum = 0.0f;
                for (int j = 0; j < 3; ++j) {
                    for (int i = 0; i < 3; ++i) {
                        sum += fusion_lum_[static_cast<size_t>(ys[j]) * w +
                                           xs[i]] *
                               static_cast<float>(ws[j] * ws[i]);
                    }
                }
                fusion_blur_[static_cast<size_t>(py) * w + px] = sum / 16.0f;
            }
        }
    }

    // Pass 2: high-resolution unsharp sharpen (helps finger/hand contours
    // look crisp and smooth after bicubic upscaling), then palette map.
    const bool sharpen =
        (s.mode == DiffMode::DiffPlus || s.mode == DiffMode::Edge ||
         s.fusion);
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
            uint16_t color = lut[idx];
            if (fusion_ok) {
                const size_t i = static_cast<size_t>(py) * w + px;
                int tr, tg, tb, vr, vg, vb;
                decode565(color, tr, tg, tb);
                decode565(fusion_rgb_[i], vr, vg, vb);
                const float lum = fusion_lum_[i] * (1.0f / 255.0f);
                const float mod = 0.80f + 0.28f * lum;
                constexpr float kVisibleMix = 0.14f;
                float r =
                    tr * mod * (1.0f - kVisibleMix) + vr * kVisibleMix;
                float g =
                    tg * mod * (1.0f - kVisibleMix) + vg * kVisibleMix;
                float b =
                    tb * mod * (1.0f - kVisibleMix) + vb * kVisibleMix;
                float detail =
                    (fusion_lum_[i] - fusion_blur_[i]) * 1.25f;
                detail = std::clamp(detail, -80.0f, 80.0f);
                r = std::clamp(r + detail, 0.0f, 255.0f);
                g = std::clamp(g + detail, 0.0f, 255.0f);
                b = std::clamp(b + detail, 0.0f, 255.0f);
                color = rgb565(static_cast<int>(r), static_cast<int>(g),
                               static_cast<int>(b));
            }
            dst[px] = color;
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

    const bool fusion_mode = s.fusion;
    auto mapX = [&](int col) {
        float p_norm = (static_cast<float>(col) + 0.5f) / kCols;
        if (fusion_mode) {
            p_norm = 0.5f +
                     (static_cast<float>(col) -
                      (static_cast<float>(kCols) - 1.0f) * 0.5f -
                      kFusionOffsetX) /
                         (static_cast<float>(kCols) * kFusionCropX);
        }
        return x + static_cast<int>(p_norm * w);
    };
    auto mapY = [&](int row) {
        float p_norm = (static_cast<float>(row) + 0.5f) / kRows;
        if (fusion_mode) {
            p_norm = 0.5f +
                     (static_cast<float>(row) -
                      (static_cast<float>(kRows) - 1.0f) * 0.5f -
                      kFusionOffsetY) /
                         (static_cast<float>(kRows) * kFusionCropY);
        }
        return y + static_cast<int>(p_norm * h);
    };
    int max_px = mapX(s.max_x);
    int max_py = mapY(s.max_y);
    max_px = std::clamp(max_px, x + 6, x + w - 7);
    max_py = std::clamp(max_py, y + 6, y + h - 7);
    canvas.blendRing(max_px, max_py, 5, kAmber, 0.95f);
    canvas.blendRing(max_px, max_py, 6, kAmber, 0.35f);
    canvas.blendPixel(max_px, max_py, kWhite, 0.95f);

    // Transparent labels: centre temperature and maximum temperature only.
    char ctext[24];
    char htext[24];
    std::snprintf(ctext, sizeof(ctext), "%.1f°C", s.center_c);
    std::snprintf(htext, sizeof(htext), "%.1f°C", s.max_c);
    const int clw = textWidth(font_small_, ctext);
    const int hlw = textWidth(font_small_, htext);

    struct Box {
        int x, y, w, h;
    };
    auto overlaps = [](const Box& a, const Box& b) {
        return a.x < b.x + b.w && a.x + a.w > b.x && a.y < b.y + b.h &&
               a.y + a.h > b.y;
    };
    auto boxAt = [](int lx, int ly, int lw) {
        return Box{lx - 1, ly - 9, lw + 2, 12};
    };
    auto clampPos = [&](int& lx, int& ly, int lw) {
        lx = std::clamp(lx, x + 2, x + w - lw - 2);
        ly = std::clamp(ly, y + 10, y + h - 4);
    };

    // Centre label: prefer just below-right of the crosshair.
    int clx = cx + 8;
    int cly = cy + 18;
    clampPos(clx, cly, clw);
    const Box center_box = boxAt(clx, cly, clw);

    // Max label: try above the hot marker, below, right, left.
    const int cand_x[4] = {max_px - hlw / 2, max_px - hlw / 2,
                           max_px + 8, max_px - hlw - 8};
    const int cand_y[4] = {max_py - 10, max_py + 17, max_py + 4, max_py + 4};
    int hlx = max_px - hlw / 2;
    int hly = max_py - 10;
    bool found = false;
    for (int i = 0; i < 4; ++i) {
        int lx = cand_x[i];
        int ly = cand_y[i];
        clampPos(lx, ly, hlw);
        const Box b = boxAt(lx, ly, hlw);
        if (!overlaps(b, center_box)) {
            hlx = lx;
            hly = ly;
            found = true;
            break;
        }
    }
    if (!found) {
        hlx = cand_x[0];
        hly = cand_y[0];
        clampPos(hlx, hly, hlw);
    }

    drawTextOutline(canvas, font_small_, clx, cly, ctext, kWhite);
    drawTextOutline(canvas, font_small_, hlx, hly, htext, kAmber);
}

void ThermoUI::drawHelp(Canvas& canvas, const UiState& s) const {
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) canvas.blendPixel(x, y, 0x0000, 0.62f);
    }
    struct Row {
        const char* key;
        const char* action;
    };
    static const Row base_rows[] = {
        {"H", "TOGGLE HELP"},
        {"D", "CYCLE FILTER MODE"},
        {"N", "CYCLE THERMAL PALETTE"},
        {"A", "TOGGLE AUTO / HOLD RANGE"},
        {"X", "FLIP LEFT / RIGHT"},
        {"F", "FREEZE / UNFREEZE FRAME"},
        {"M", "CYCLE FUSION / FULL VIEW"},
        {"P", "TAKE SCREENSHOT  (FN+P)"},
        {"ESC", "SHORT HELP / HOLD EXIT"},
    };
    static const Row align_row = {"IJKL U/O", "FUSION NUDGE / ZOOM"};
    const bool fusion_mode = s.fusion;
    const int row_count =
        static_cast<int>(sizeof(base_rows) / sizeof(base_rows[0])) +
        (fusion_mode ? 1 : 0);
    const int x = 12;
    const int w = 296;
    const int h = row_count * 10 + 54;
    const int y = std::max(4, (kH - h) / 2);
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

    auto drawRow = [&](const Row& row, int baseline) {
        drawText(canvas, font_bold9_, x + 12, baseline, row.key, kAmber);
        drawText(canvas, font_body_, x + 70, baseline, row.action, kText);
    };
    int baseline = y + 33;
    const int base_count =
        static_cast<int>(sizeof(base_rows) / sizeof(base_rows[0]));
    for (int i = 0; i < base_count; ++i) {
        if (fusion_mode && i == base_count - 1) {
            drawRow(align_row, baseline);
            baseline += 10;
        }
        drawRow(base_rows[i], baseline);
        baseline += 10;
    }
    const int footer_y = y + 33 + row_count * 10 - 7 + 13;
    canvas.hline(x + 12, x + w - 13, footer_y - 13, kGridDim);
    drawText(canvas, font_small_, x + 12, footer_y,
             "DIFF+: TEMP+MED+BILAT+SOBEL  FUSION: CAM+THERMAL", kAccent,
             255);
    drawText(canvas, font_small_, x + 12, footer_y + 10,
             "DIFF: TEMP+MED  EDGE: MED+BILAT+SOBEL  RAW: OFF", kDim);
    (void)s;
}

void ThermoUI::drawToast(Canvas& canvas, const char* text, bool ok) const {
    if (text == nullptr || *text == '\0') return;
    const int tw = textWidth(font_bold9_, text);
    const int w = tw + 20;
    const int h = 24;
    const int x = (kW - w) / 2;
    const int y = (kH - h) / 2 - 8;
    canvas.blendRect(x, y, w, h, kPanelHi, 0.90f);
    const uint16_t border = ok ? kAccent : kRed;
    canvas.hline(x, x + w - 1, y, border);
    canvas.hline(x, x + w - 1, y + h - 1, border);
    canvas.vline(x, y, y + h - 1, border);
    canvas.vline(x + w - 1, y, y + h - 1, border);
    drawText(canvas, font_bold9_, x + 10, y + 16, text,
             ok ? kWhite : kRed);
}

void ThermoUI::drawNoSensor(Canvas& canvas, const UiState& s) {
    const int x = 18;
    const int y = 28;
    const int w = 284;
    const int h = 112;
    canvas.fillRect(x, y, w, h, kPanelHi);
    canvas.hline(x, x + w - 1, y, kRed);
    canvas.hline(x, x + w - 1, y + h - 1, kRed);
    canvas.vline(x, y, y + h - 1, kRed);
    canvas.vline(x + w - 1, y, y + h - 1, kRed);
    drawTextCenter(canvas, font_title_, kW / 2, y + 26,
                   "MLX90640 NOT DETECTED", kAmber);
    canvas.hline(x + 24, x + w - 25, y + 37, kGrid);
    drawTextCenter(canvas, font_body_, kW / 2, y + 55,
                   "CHECK ext_5v_out / I2C-1 @ 0x33", kText);
    std::string err = s.sensor_error.empty() ? "retrying..." : s.sensor_error;
    drawTextCenter(canvas, font_small_, kW / 2, y + 74, err, kDim);
    drawTextCenter(canvas, font_small_, kW / 2, y + 94,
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
            canvas.hline(3, 44, 80, kGridDim);
            drawText(canvas, font_bold9_, 3, 98,
                     s.freeze ? "FROZEN" : (s.auto_range ? "AUTO" : "HOLD"),
                     s.freeze ? kAmber : kAccent);
            std::snprintf(buf, sizeof(buf), "FPS %.1f", s.fps);
            drawText(canvas, font_small_, 3, 112, buf, kDim);
            if (s.fusion) {
                const char* cam = s.visible_ready
                                      ? "CAM OK"
                                      : (s.visible_error ? "CAM OFF"
                                                         : "CAM WAIT");
                const uint16_t ccol =
                    s.visible_ready ? kGreen
                                    : (s.visible_error ? kRed : kAmber);
                drawText(canvas, font_small_, 3, 126, cam, ccol);
            }
        } else {
            drawText(canvas, font_small_, 3, 58, "NO", kRed);
            drawText(canvas, font_small_, 3, 68, "SENSOR", kRed);
        }

        // Right HUD column with a wide colour bar and temperature ticks.
        drawText(canvas, font_bold9_, 275, 15,
                 s.fusion ? "FUSION" : diffModeName(s.mode), kAccent);
        drawText(canvas, font_small_, 275, 26, paletteName(s.palette), kDim);
        const int bar_x = 306;
        const int bar_y = 36;
        const int bar_w = 10;
        const int bar_h = 110;
        const int palette_idx =
            std::clamp(s.palette, 0, ThermoUI::paletteCount() - 1);
        for (int yy = 0; yy < bar_h; ++yy) {
            const float t = 1.0f - static_cast<float>(yy) /
                                      static_cast<float>(bar_h - 1);
            const int idx = static_cast<int>(std::lround(t * 255.0f));
            canvas.fillRect(bar_x, bar_y + yy, bar_w, 1,
                            palette_lut_[palette_idx][idx]);
        }
        canvas.hline(bar_x - 1, bar_x + bar_w, bar_y - 1, kGridBright);
        canvas.hline(bar_x - 1, bar_x + bar_w, bar_y + bar_h, kGridBright);
        canvas.vline(bar_x - 1, bar_y - 1, bar_y + bar_h, kGridBright);
        canvas.vline(bar_x + bar_w, bar_y - 1, bar_y + bar_h, kGridBright);

        const float span = std::max(0.1f, s.range_hi - s.range_lo);
        for (int i = 0; i <= 8; ++i) {
            const int tick_y =
                bar_y + static_cast<int>(std::lround(
                            static_cast<float>(i) * (bar_h - 1) / 8.0f));
            const bool major = (i % 2) == 0;
            canvas.hline(major ? 302 : 303, 304, tick_y,
                         major ? kDim : kGridBright);
            if (major) {
                const float t =
                    1.0f - static_cast<float>(i) / 8.0f;
                const float temp = s.range_lo + span * t;
                std::snprintf(buf, sizeof(buf), "%.0f°C", temp);
                drawTextRight(canvas, font_small_, 300, tick_y + 3, buf,
                              kText);
            }
        }
        drawText(canvas, font_small_, 275, 161, "M VIEW", kDim2);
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
    drawText(canvas, font_small_, 20 + title_w + 5, 13, "MLX90640", kDim);

    // Top-right sensor, rate, battery and clock.
    const uint16_t link_color = s.sensor_ready ? kGreen : kRed;
    canvas.filledCircle(160, 9, 2, link_color, 0.85f);
    canvas.pixel(160, 9, kWhite);
    drawText(canvas, font_small_, 167, 13, "0x33",
             s.sensor_ready ? kDim : kRed);
    char buf[64];
    if (s.sensor_ready && s.fps > 0.05f) {
        std::snprintf(buf, sizeof(buf), "%.1fHz", s.fps);
    } else {
        std::snprintf(buf, sizeof(buf), "--Hz");
    }
    drawText(canvas, font_small_, 193, 13, buf, s.sensor_ready ? kDim : kDim2);

    const std::string clock = s.clock;
    const int clock_w = textWidth(font_small_, clock);
    const int clock_x = 316 - clock_w;
    drawText(canvas, font_small_, clock_x, 13, clock, kText, 255);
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

    if (!s.sensor_ready) {
        drawNoSensor(canvas, s);
        drawText(canvas, font_small_, 5, 165,
                 "H HELP  D MODE  N PAL  A RNG  F FRZ  P SNAP  M VIEW  ESC",
                 kDim2);
        if (s.help) drawHelp(canvas, s);
        return;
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

    // Right telemetry panel.
    const int xl = 195;
    const int xr = 314;
    drawText(canvas, font_body_, xl, 31, "THERMAL", kAccent);
    const bool cam_pending =
        s.fusion && s.sensor_ready && !s.freeze && s.full_ready &&
        !s.visible_ready;
    const char* live = !s.sensor_ready
                           ? "NO SENSOR"
                           : (s.freeze ? "FROZEN"
                                       : (!s.full_ready ? "WAIT"
                                                        : (cam_pending
                                                               ? (s.visible_error
                                                                      ? "CAM OFF"
                                                                      : "CAM WAIT")
                                                               : "LIVE")));
    const uint16_t live_col =
        !s.sensor_ready ? kRed
                        : (s.freeze ? kAmber
                                    : (cam_pending
                                           ? (s.visible_error ? kRed : kAmber)
                                           : kGreen));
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
        row(88, "MAX", buf, kAmber);
    } else {
        row(88, "MAX", "--", kDim2);
    }
    canvas.hline(194, 314, 96, kGridDim);

    row(108, "MODE", diffModeName(s.mode), kAccent);
    row(118, "PALETTE", paletteName(s.palette), kText);
    if (s.sensor_ready) {
        std::snprintf(buf, sizeof(buf), "TA %.1f°C  VDD %.2fV", s.ambient_c,
                      s.vdd);
        drawText(canvas, font_small_, xl, 131, buf, kDim);
        std::snprintf(buf, sizeof(buf), "FPS %.1f  dT %.2f°C", s.fps,
                      s.frame_delta);
        drawText(canvas, font_small_, xl, 141, buf, kDim2);
    } else {
        drawText(canvas, font_small_, xl, 131, "WAITING FOR I2C", kDim2);
    }

    // Bottom hints.
    drawText(canvas, font_small_, 5, 165,
             "H HELP  D MODE  N PAL  A RNG  F FRZ  P SNAP  M VIEW  ESC",
             kDim2);

    if (s.help) drawHelp(canvas, s);
}

}  // namespace tn
