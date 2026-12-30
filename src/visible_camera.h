#ifndef THERMONANO_VISIBLE_CAMERA_H
#define THERMONANO_VISIBLE_CAMERA_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tn {

// Cardputer Zero IMX219 visible-light camera (libcamera) used by the dual-light
// fusion mode. Frames are captured on a background thread so the thermal UI
// stays responsive while the CSI camera starts up or retries.
class VisibleCamera {
public:
    VisibleCamera();
    ~VisibleCamera();

    VisibleCamera(const VisibleCamera&) = delete;
    VisibleCamera& operator=(const VisibleCamera&) = delete;

    void start();
    void stop();

    uint64_t frameSequence() const;
    bool snapshot(std::vector<uint16_t>& rgb565, int& width, int& height) const;
    std::string lastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace tn

#endif
