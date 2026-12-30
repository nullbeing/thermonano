#ifndef THERMONANO_UI_H
#define THERMONANO_UI_H

#include "canvas.h"
#include "enhance.h"
#include "ttf_text.h"

#include <cstdint>
#include <string>
#include <vector>

namespace tn {

struct UiState {
    bool sensor_ready = false;
    std::string sensor_error;
    bool full_ready = false;
    float frame[kPixels] = {0};
    float center_c = 0.0f;
    float max_c = 0.0f;
    float min_c = 0.0f;
    float avg_c = 0.0f;
    int max_x = 0;
    int max_y = 0;
    int min_x = 0;
    int min_y = 0;
    float ambient_c = 0.0f;
    float vdd = 0.0f;
    float fps = 0.0f;
    float frame_delta = 0.0f;
    DiffMode mode = DiffMode::DiffPlus;
    int palette = 0;
    bool visible_ready = false;
    bool visible_error = false;
    const uint16_t* visible_rgb = nullptr;
    int visible_w = 0;
    int visible_h = 0;
    int fusion_dx = 0;
    int fusion_dy = 0;
    int fusion_zoom = 100;
    bool freeze = false;
    bool auto_range = true;
    bool fullscreen = false;
    bool fusion = false;
    bool help = false;
    float range_lo = 15.0f;
    float range_hi = 30.0f;
    int battery = -1;
    char clock[16] = "--:--:--";
    double now = 0.0;
};

class ThermoUI {
public:
    ThermoUI();

    bool loadFonts(const std::vector<std::string>& dirs);
    void render(Canvas& canvas, const UiState& state);
    void drawToast(Canvas& canvas, const char* text, bool ok) const;

    static const char* paletteName(int index);
    static int paletteCount();

private:
    struct Tap {
        int idx[4];
        float w[4];
    };

    void buildTaps();
    void buildPalettes();
    void drawHelp(Canvas& canvas, const UiState& s) const;
    void drawNoSensor(Canvas& canvas, const UiState& s);
    void drawThermalView(Canvas& canvas, const UiState& s, int x, int y,
                         int w, int h, bool full);
    void drawMarkers(Canvas& canvas, const UiState& s, int x, int y, int w,
                     int h) const;

    TtfText font_small_;
    TtfText font_body_;
    TtfText font_bold9_;
    TtfText font_bold10_;
    TtfText font_title_;
    TtfText font_big_;

    std::vector<Tap> x_taps_normal_;
    std::vector<Tap> y_taps_normal_;
    std::vector<Tap> x_taps_full_;
    std::vector<Tap> y_taps_full_;
    std::vector<Tap> x_taps_fusion_normal_;
    std::vector<Tap> y_taps_fusion_normal_;
    std::vector<Tap> x_taps_fusion_full_;
    std::vector<Tap> y_taps_fusion_full_;
    uint16_t palette_lut_[8][256] = {};
    std::vector<float> temp_normal_;
    std::vector<float> temp_full_;
    std::vector<uint16_t> fusion_rgb_;
    std::vector<float> fusion_lum_;
    std::vector<float> fusion_blur_;
};

}  // namespace tn

#endif
