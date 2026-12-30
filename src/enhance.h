#ifndef THERMONANO_ENHANCE_H
#define THERMONANO_ENHANCE_H

#include "thermal.h"

#include <algorithm>

namespace tn {

enum class DiffMode {
    DiffPlus = 0,  // adaptive temporal difference + cross median + edge enhance
    Diff = 1,      // adaptive temporal difference + cross median
    Edge = 2,      // spatial cross median + Sobel edge enhancement only
    Raw = 3,       // no enhancement (comparison)
};

inline int diffModeCount() { return 4; }

inline const char* diffModeName(DiffMode m) {
    switch (m) {
        case DiffMode::DiffPlus: return "DIFF+";
        case DiffMode::Diff: return "DIFF";
        case DiffMode::Edge: return "EDGE";
        case DiffMode::Raw: return "RAW";
    }
    return "RAW";
}

class ImageEnhancer {
public:
    ImageEnhancer();

    void reset();
    void setMode(DiffMode mode) {
        if (mode != mode_) {
            mode_ = mode;
            reset();
        }
    }
    DiffMode mode() const { return mode_; }

    void setDenoisePasses(int passes) {
        denoise_passes_ = std::clamp(passes, 1, 8);
    }
    int denoisePasses() const { return denoise_passes_; }

    // Input is the calibrated 32x24 temperature frame (deg C).
    // Output is the enhanced 32x24 frame; frame_delta is the mean absolute
    // difference to the previous raw frame (the motion/noise measure).
    void process(const float in[kPixels], float out[kPixels],
                 float& frame_delta);

private:
    void spatialDiff(const float src[kPixels], float dst[kPixels]);
    void bilateral(const float src[kPixels], float dst[kPixels]);
    void edgeEnhance(const float src[kPixels], float dst[kPixels]);
    void applySpatial(const float src[kPixels], float dst[kPixels], bool edge);

    DiffMode mode_ = DiffMode::DiffPlus;
    int denoise_passes_ = 2;
    bool have_prev_ = false;
    float prev_raw_[kPixels] = {0};
    float smooth_[kPixels] = {0};
    float med_[kPixels] = {0};
    float blur_[kPixels] = {0};
    float tmp_[kPixels] = {0};
};

}  // namespace tn

#endif
