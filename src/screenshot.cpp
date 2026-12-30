#include "screenshot.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace tn {
namespace {

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    static const std::array<uint32_t, 256> table = []() {
        std::array<uint32_t, 256> t {};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    crc = crc ^ 0xFFFFFFFFU;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;
}

void appendU32BE(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

void appendChunk(std::vector<uint8_t>& out, const char type[4],
                 const std::vector<uint8_t>& data) {
    appendU32BE(out, static_cast<uint32_t>(data.size()));
    const size_t type_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t crc =
        crc32Update(0, out.data() + type_start, 4 + data.size());
    appendU32BE(out, crc);
}

uint32_t adler32(const std::vector<uint8_t>& data) {
    uint32_t a = 1;
    uint32_t b = 0;
    for (uint8_t v : data) {
        a += v;
        if (a >= 65521U) a -= 65521U;
        b += a;
        if (b >= 65521U) b -= 65521U;
    }
    return (b << 16) | a;
}

std::string screenshotPath() {
    const char* home = std::getenv("HOME");
    const std::string dir =
        (home != nullptr && *home != '\0') ? home : "/tmp";
    const time_t now = std::time(nullptr);
    struct tm local {};
    localtime_r(&now, &local);
    char base[256];
    std::snprintf(base, sizeof(base),
                  "%s/thermonano_screenshot_%04d%02d%02d_%02d%02d%02d",
                  dir.c_str(), local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    std::string path = std::string(base) + ".png";
    int suffix = 1;
    while (::access(path.c_str(), F_OK) == 0) {
        path = std::string(base) + "_" + std::to_string(suffix++) + ".png";
    }
    return path;
}

}  // namespace

std::string saveScreenshot(const Canvas& canvas) {
    if (canvas.width() <= 0 || canvas.height() <= 0) return {};
    const int w = canvas.width();
    const int h = canvas.height();
    const uint16_t* pixels = canvas.data();

    // Raw PNG scanlines: filter byte 0 followed by RGB888 pixels.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + w * 3));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            const uint16_t p = pixels[static_cast<size_t>(y) * w + x];
            const int r = ((p >> 11) & 0x1F) * 255 / 31;
            const int g = ((p >> 5) & 0x3F) * 255 / 63;
            const int b = (p & 0x1F) * 255 / 31;
            raw.push_back(static_cast<uint8_t>(r));
            raw.push_back(static_cast<uint8_t>(g));
            raw.push_back(static_cast<uint8_t>(b));
        }
    }

    // zlib stream using uncompressed (stored) deflate blocks.
    std::vector<uint8_t> z;
    z.reserve(raw.size() + raw.size() / 65535 * 5 + 64);
    z.push_back(0x78);
    z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        const bool last = (pos + chunk) >= raw.size();
        z.push_back(last ? 0x01 : 0x00);
        z.push_back(static_cast<uint8_t>(chunk & 0xFF));
        z.push_back(static_cast<uint8_t>((chunk >> 8) & 0xFF));
        const uint16_t nlen = static_cast<uint16_t>(~chunk);
        z.push_back(static_cast<uint8_t>(nlen & 0xFF));
        z.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<long>(pos),
                 raw.begin() + static_cast<long>(pos + chunk));
        pos += chunk;
    }
    if (raw.empty()) {
        z.push_back(0x01);
        z.push_back(0x00);
        z.push_back(0x00);
        z.push_back(0xFF);
        z.push_back(0xFF);
    }
    const uint32_t checksum = adler32(raw);
    z.push_back(static_cast<uint8_t>((checksum >> 24) & 0xFF));
    z.push_back(static_cast<uint8_t>((checksum >> 16) & 0xFF));
    z.push_back(static_cast<uint8_t>((checksum >> 8) & 0xFF));
    z.push_back(static_cast<uint8_t>(checksum & 0xFF));

    std::vector<uint8_t> png;
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    png.insert(png.end(), signature, signature + 8);

    std::vector<uint8_t> ihdr;
    appendU32BE(ihdr, static_cast<uint32_t>(w));
    appendU32BE(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(2);  // colour type: truecolour RGB
    ihdr.push_back(0);  // compression
    ihdr.push_back(0);  // filter
    ihdr.push_back(0);  // interlace
    appendChunk(png, "IHDR", ihdr);
    appendChunk(png, "IDAT", z);
    appendChunk(png, "IEND", {});

    const std::string path = screenshotPath();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return {};
    out.write(reinterpret_cast<const char*>(png.data()),
              static_cast<std::streamsize>(png.size()));
    if (!out) return {};
    return path;
}

}  // namespace tn
