#ifndef THERMONANO_THERMAL_H
#define THERMONANO_THERMAL_H

#include "MLX90640_API.h"

#include <cstdint>
#include <string>

namespace tn {

constexpr int kCols = 32;
constexpr int kRows = 24;
constexpr int kPixels = kCols * kRows;

struct ThermalFrame {
    float temp[kPixels] = {0};
    float center_c = 0.0f;
    float max_c = 0.0f;
    float min_c = 0.0f;
    float avg_c = 0.0f;
    float ambient_c = 0.0f;
    float vdd = 0.0f;
    int max_x = 0;
    int max_y = 0;
    int min_x = 0;
    int min_y = 0;
    int subpage = 0;
    bool full_ready = false;
};

class MlxCamera {
public:
    MlxCamera();
    ~MlxCamera();

    bool init(const char* i2c_device, uint8_t address, std::string& error);
    void close();
    bool ready() const { return ready_; }

    // Returns true when a valid frame was read. The output contains the
    // combined 32x24 frame (both subpages once full_ready is true).
    bool readFrame(ThermalFrame& frame, std::string& error);

    float ambient_c() const { return ambient_c_; }
    float vdd() const { return vdd_; }

    // MLX90640 pixel order can be mirrored depending on mounting; default
    // mirrors horizontally to match the Cardputer Zero screen orientation.
    void setFlipH(bool flip) { flip_h_ = flip; }
    bool flipH() const { return flip_h_; }

private:
    bool flip_h_ = true;
    bool ready_ = false;
    uint8_t address_ = 0x33;
    paramsMLX90640 params_{};
    uint16_t raw_frame_[834] = {0};
    float combined_[kPixels] = {0};
    bool seen_subpage_[2] = {false, false};
    bool full_ready_ = false;
    float ambient_c_ = 0.0f;
    float vdd_ = 0.0f;
};

}  // namespace tn

#endif
