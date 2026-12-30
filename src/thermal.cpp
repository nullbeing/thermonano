#include "thermal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

bool mlx90640_i2c_open(const char* device);
void mlx90640_i2c_close();

namespace tn {

MlxCamera::MlxCamera() = default;

MlxCamera::~MlxCamera() { close(); }

bool MlxCamera::init(const char* i2c_device, uint8_t address,
                     std::string& error) {
    close();
    address_ = address;
    if (!mlx90640_i2c_open(i2c_device)) {
        error = "cannot open I2C device";
        return false;
    }

    uint16_t ee[kPixels + 64] = {0};
    int ret = MLX90640_DumpEE(address_, ee);
    if (ret != MLX90640_NO_ERROR) {
        error = "EEPROM read failed";
        close();
        return false;
    }
    std::memset(&params_, 0, sizeof(params_));
    ret = MLX90640_ExtractParameters(ee, &params_);
    if (ret != MLX90640_NO_ERROR) {
        error = "calibration extract failed";
        close();
        return false;
    }

    // 16 Hz refresh rate: with the I2C bus at 400 kHz a full frame takes
    // about 40 ms, so the subpages stay fresh.
    MLX90640_SetRefreshRate(address_, 0x05);

    // Warm up: discard two frames so the sensor's alternating subpages and
    // the first analog measurements settle before we expose data.
    for (int i = 0; i < 2; ++i) {
        uint16_t discard[834] = {0};
        const int r = MLX90640_GetFrameData(address_, discard);
        if (r < 0 && i == 1) {
            error = "frame warm-up failed";
            close();
            return false;
        }
    }
    seen_subpage_[0] = false;
    seen_subpage_[1] = false;
    full_ready_ = false;
    std::memset(combined_, 0, sizeof(combined_));
    ready_ = true;
    return true;
}

void MlxCamera::close() {
    mlx90640_i2c_close();
    ready_ = false;
}

bool MlxCamera::readFrame(ThermalFrame& out, std::string& error) {
    if (!ready_) {
        error = "sensor not ready";
        return false;
    }
    const int ret = MLX90640_GetFrameData(address_, raw_frame_);
    if (ret < 0) {
        error = "frame read failed";
        return false;
    }
    const int subpage = ret & 1;
    ambient_c_ = MLX90640_GetTa(raw_frame_, &params_);
    vdd_ = MLX90640_GetVdd(raw_frame_, &params_);
    MLX90640_CalculateTo(raw_frame_, &params_, 0.95f, 25.0f, combined_);
    if (params_.brokenPixels[0] != 0xFFFF) {
        MLX90640_BadPixelsCorrection(params_.brokenPixels, combined_, 1,
                                     &params_);
    }
    if (params_.outlierPixels[0] != 0xFFFF) {
        MLX90640_BadPixelsCorrection(params_.outlierPixels, combined_, 1,
                                     &params_);
    }
    seen_subpage_[subpage] = true;
    out.subpage = subpage;
    out.ambient_c = ambient_c_;
    out.vdd = vdd_;

    std::memcpy(out.temp, combined_, sizeof(combined_));
    if (flip_h_) {
        for (int y = 0; y < kRows; ++y) {
            float* row = out.temp + y * kCols;
            for (int x = 0; x < kCols / 2; ++x) {
                std::swap(row[x], row[kCols - 1 - x]);
            }
        }
    }
    float min_v = 1e9f;
    float max_v = -1e9f;
    float sum = 0.0f;
    int n = 0;
    out.max_x = out.max_y = out.min_x = out.min_y = 0;
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            const float v = out.temp[y * kCols + x];
            if (!std::isfinite(v) || v < -40.0f || v > 300.0f) continue;
            if (v < min_v) {
                min_v = v;
                out.min_x = x;
                out.min_y = y;
            }
            if (v > max_v) {
                max_v = v;
                out.max_x = x;
                out.max_y = y;
            }
            sum += v;
            ++n;
        }
    }
    if (n == 0) {
        error = "no valid pixels";
        return false;
    }
    full_ready_ = full_ready_ ||
                  (seen_subpage_[0] && seen_subpage_[1] && n > kPixels / 2);
    out.full_ready = full_ready_;
    out.min_c = min_v;
    out.max_c = max_v;
    out.avg_c = sum / static_cast<float>(n);
    const float c0 = out.temp[11 * kCols + 15];
    const float c1 = out.temp[11 * kCols + 16];
    const float c2 = out.temp[12 * kCols + 15];
    const float c3 = out.temp[12 * kCols + 16];
    out.center_c = (c0 + c1 + c2 + c3) * 0.25f;
    return true;
}

}  // namespace tn
