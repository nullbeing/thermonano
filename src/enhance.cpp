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
    if (mode_ == DiffMode::Edge) {
        // Spatial edge mode: no temporal memory, just cross median and
        // Sobel-guided sharpening (for fast motion / comparison).
        for (int i = 0; i < kPixels; ++i) prev_raw_[i] = in[i];
        have_prev_ = true;
        applySpatial(in, out, true);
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

    applySpatial(smooth_, out, mode_ == DiffMode::DiffPlus);
}

void ImageEnhancer::applySpatial(const float src[kPixels], float dst[kPixels],
                                 bool edge) {
    spatialDiff(src, med_);
    float* a = med_;
    float* b = tmp_;
    for (int pass = 0; pass < denoise_passes_; ++pass) {
        bilateral(a, b);
        float* t = a;
        a = b;
        b = t;
    }
    if (edge) {
        edgeEnhance(a, dst);
    } else {
        for (int i = 0; i < kPixels; ++i) dst[i] = a[i];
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

void ImageEnhancer::bilateral(const float src[kPixels], float dst[kPixels]) {
    // 3x3 edge-preserving bilateral filter: smooths flat/noisy regions while
    // keeping warm-hand outlines and finger gaps sharp.
    constexpr float kSigmaRange = 1.5f;  // deg C
    const float inv2r = 1.0f / (2.0f * kSigmaRange * kSigmaRange);
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            const float center = src[y * kCols + x];
            float sum = 0.0f;
            float weight_sum = 0.0f;
            for (int oy = -1; oy <= 1; ++oy) {
                const int yy = clampY(y + oy);
                const float wsy = (oy == 0) ? 1.0f : 0.60653066f;
                for (int ox = -1; ox <= 1; ++ox) {
                    const int xx = clampX(x + ox);
                    const float wsx = (ox == 0) ? 1.0f : 0.60653066f;
                    const float v = src[yy * kCols + xx];
                    const float dv = v - center;
                    const float w = wsx * wsy * std::exp(-(dv * dv) * inv2r);
                    sum += v * w;
                    weight_sum += w;
                }
            }
            dst[y * kCols + x] =
                weight_sum > 1e-6f ? sum / weight_sum : center;
        }
    }
}

void ImageEnhancer::edgeEnhance(const float src[kPixels],
                                float dst[kPixels]) {
    // 3x3 box blur -> local detail difference.
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kCols; ++x) {
            float sum = 0.0f;
            for (int oy = -1; oy <= 1; ++oy) {
                const int yy = clampY(y + oy);
                for (int ox = -1; ox <= 1; ++ox) {
                    sum += src[yy * kCols + clampX(x + ox)];
                }
            }
            blur_[y * kCols + x] = sum / 9.0f;
        }
    }
    // Sobel edge magnitude + Laplacian/unsharp difference. Flat pixels get
    // little gain (noise stays quiet); real edges get a crisp boost.
    constexpr float kGradLow = 0.35f;
    constexpr float kGradHigh = 1.60f;
    constexpr float kAmount = 0.66f;
    constexpr float kMaxBoost = 1.8f;
    for (int y = 0; y < kRows; ++y) {
        const int ym = clampY(y - 1);
        const int yp = clampY(y + 1);
        for (int x = 0; x < kCols; ++x) {
            const int xm = clampX(x - 1);
            const int xp = clampX(x + 1);
            const float tl = src[ym * kCols + xm];
            const float tc = src[ym * kCols + x];
            const float tr = src[ym * kCols + xp];
            const float ml = src[y * kCols + xm];
            const float mc = src[y * kCols + x];
            const float mr = src[y * kCols + xp];
            const float bl = src[yp * kCols + xm];
            const float bc = src[yp * kCols + x];
            const float br = src[yp * kCols + xp];
            const float gx = (-tl + tr - 2.0f * ml + 2.0f * mr - bl + br);
            const float gy = (-tl - 2.0f * tc - tr + bl + 2.0f * bc + br);
            const float grad = std::hypot(gx, gy) * 0.25f;
            float t = (grad - kGradLow) / (kGradHigh - kGradLow);
            t = std::clamp(t, 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);
            const float lap = 4.0f * mc - (tc + bc + ml + mr);
            const float detail = mc - blur_[y * kCols + x];
            const float edge = 0.60f * detail + 0.16f * lap;
            const float gain = kAmount * (0.25f + 0.75f * t);
            const float delta = std::clamp(gain * edge, -kMaxBoost, kMaxBoost);
            dst[y * kCols + x] = mc + delta;
        }
    }
}

}  // namespace tn
