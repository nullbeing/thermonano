#ifndef THERMONANO_TTF_TEXT_H
#define THERMONANO_TTF_TEXT_H

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace tn {

class Canvas;

class TtfText {
public:
    TtfText() = default;
    ~TtfText();

    TtfText(const TtfText&) = delete;
    TtfText& operator=(const TtfText&) = delete;

    bool load(const char* path, int pixel_size);
    void reset();

    bool valid() const { return face_ != nullptr; }
    int pixelSize() const { return pixel_size_; }
    int lineHeight() const { return height_; }

    int textWidth(const char* text) const;
    int textWidth(const std::string& text) const { return textWidth(text.c_str()); }

    void draw(Canvas& canvas, int x, int baseline, const char* text,
              uint16_t color, uint8_t alpha = 255, int max_width = -1) const;

private:
    struct Glyph {
        int width = 0;
        int height = 0;
        int bearing_x = 0;
        int bearing_y = 0;
        int advance = 0;
        std::vector<uint8_t> coverage;
    };

    const Glyph* glyphFor(uint32_t codepoint) const;

    FT_Library library_ = nullptr;
    FT_Face face_ = nullptr;
    int pixel_size_ = 0;
    int height_ = 0;
    mutable std::unordered_map<uint32_t, Glyph> cache_;
};

}  // namespace tn

#endif
