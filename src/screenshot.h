#ifndef THERMONANO_SCREENSHOT_H
#define THERMONANO_SCREENSHOT_H

#include "canvas.h"

#include <string>

namespace tn {

// Saves the current 320x170 RGB565 canvas as a PNG under the user's home
// directory. Returns the written path, or an empty string on failure.
std::string saveScreenshot(const Canvas& canvas);

}  // namespace tn

#endif
