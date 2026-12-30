#include "enhance.h"

#include <algorithm>
#include <cmath>

namespace tn {

namespace {

float median5(float a, float b, float c, float d, float e) {
    float v[5] = {a, b, c, d, e};
    // Small insertion sort for 5 elements.
    for (int i = 1; i < 5; ++i) {
        float key = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > key) {
            v[j + 1] = v[j];
            --j;
        }
        v[j + 1] = key;
    }
    return v[2];
}

inline int clampX(int x) { return x < 0 ? 0 : (x >= kCols ? kCols - 1 : x); }
inline int clampY(int y) { return y < 0 ? 0 : (y >= kRows ? kRows - 1 : y); }

}  // namespace

ImageEnhancer::ImageEnhancer() { reset(); }

void ImageEnhancer::reset() {
    have_prev_ = false;
    for (int i = 0; i < kPixels; ++i) {
        prev_raw_[i] = 0.0f;
        smooth_[i] = 0.0f;
        med_[i] = 0.0f;
        blur_[i] = 0.0f;
        tmp_[i] = 0.0f;
    }
}

void ImageEnhancer::process(const float in[kPixels], float out[kPixels],
                            float& frame_delta) {
    frame_delta = 0.0f;
    if (mode_ == DiffMode::Raw) {
        for (int i = 0; i < kPixels; ++i) {
            smooth_[i] = in[i];
            prev_raw_[i] = in[i];
            out[i] = in[i];
        }
        have_prev_ = true;
        return;
    }

    if (!have_prev_) {
        for (int i = 0; i < kPixels; ++i) {
            smooth_[i] = in[i];
            prev_raw_[i] = in[i];
        }
        have_prev_ = true;
    } else {
        // Frame-difference adaptive temporal filter. Still pixels get a
        // strong low-pass (smooths sensor/speckle noise); pixels whose
        // frame-to-frame difference exceeds the motion threshold are
        // updated immediately so moving warm objects keep crisp edges.
        float sum_diff = 0.0f;
        constexpr float kMotionLow = 0.28f;   // deg C
        constexpr float kMotionHigh = 0.90f;  // deg C
        constexpr float kStaticBlend = 0.22f;
        for (int i = 0; i < kPixels; ++i) {
            const float d = std::fabs(in[i] - prev_raw_[i]);
            sum_diff += d;
            float t = (d - kMotionLow) / (kMotionHigh - kMotionLow);
            t = std::clamp(t, 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);  // smoothstep
            const float alpha = kStaticBlend + (1.0f - kStaticBlend) * t;
            smooth_[i] += alpha * (in[i] - smooth_[i]);
            prev_raw_[i] = in[i];
        }
        frame_delta = sum_diff / static_cast<float>(kPixels);
    }

    if (mode_ == DiffMode::DiffPlus) {
        spatialDiffPlus(smooth_, out);
    } else {
        spatialDiff(smooth_, out);
    }
}

void ImageEnhancer::spatialDiff(const float src[kPixels], float dst[kPixels]) {
    // 5-point cross median: rejects isolated speckle while keeping 1-pixel
    // hot spots better than a full 3x3 median.
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            const int i = y * kCols + x;
            const float c = src[i];
            const float l = src[y * kCols + clampX(x - 1)];
            const float r = src[y * kCols + clampX(x + 1)];
            const float u = src[clampY(y - 1) * kCols + x];
            const float d = src[clampY(y + 1) * kCols + x];
            dst[i] = median5(c, l, r, u, d);
        }
    }
}

void ImageEnhancer::spatialDiffPlus(const float src[kPixels],
                                    float dst[kPixels]) {
    spatialDiff(src, med_);
    // 3x3 box blur of the median image.
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            float sum = 0.0f;
            for (int oy = -1; oy <= 1; ++oy) {
                const int yy = clampY(y + oy);
                for (int ox = -1; ox <= 1; ++ox) {
                    sum += med_[yy * kCols + clampX(x + ox)];
                }
            }
            blur_[y * kCols + x] = sum / 9.0f;
        }
    }
    // Unsharp mask (spatial difference): adds back local detail lost to
    // the median/blur. Clamped so quiet-scene noise is not over-amplified.
    constexpr float kAmount = 0.42f;
    constexpr float kMaxBoost = 1.4f;
    for (int i = 0; i < kPixels; ++i) {
        float delta = (med_[i] - blur_[i]) * kAmount;
        delta = std::clamp(delta, -kMaxBoost, kMaxBoost);
        tmp_[i] = med_[i] + delta;
        dst[i] = tmp_[i];
    }
}

}  // namespace tn
