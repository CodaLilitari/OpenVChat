// OpenVChat libvchat — GIF87a/GIF89a reader and writer for V-Chat world textures.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/png8.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vchat::gif {

struct GifImage {
    png8::IndexedImage image;
    std::optional<uint8_t> transparent;  // GIF89a graphic control transparency index, if set

    // Expand to RGBA8888 using V-Chat's client rule (vcgfx20.dll 0x11003954):
    // use the GIF's own transparency entry if it has one, otherwise pure green (0, 255, 0).
    std::vector<uint8_t> to_rgba_vchat() const;
};

GifImage read(const uint8_t* data, size_t size);
GifImage read(const std::vector<uint8_t>& data);
GifImage load(const std::string& path);

std::vector<uint8_t> write(const png8::IndexedImage& image);
void save(const png8::IndexedImage& image, const std::string& path);

} // namespace vchat::gif
