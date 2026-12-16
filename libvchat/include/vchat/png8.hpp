// OpenVChat libvchat — 8-bit palette PNG reader/writer (and 32-bit RGBA loader for HD packs).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vchat::png8 {

constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

struct RGB {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const RGB& o) const { return r == o.r && g == o.g && b == o.b; }
    bool operator!=(const RGB& o) const { return !(*this == o); }
};

struct IndexedImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;
    std::vector<RGB> palette;
    std::optional<std::vector<uint8_t>> alpha;  // tRNS chunk if present
    std::vector<std::string> chunks;            // chunk types in file order

    IndexedImage crop(uint32_t x, uint32_t y, uint32_t w, uint32_t h) const;
    std::vector<uint8_t> index_of(RGB rgb) const;

    // Expand to RGBA8888 applying either an explicit transparent palette index
    // or colour-key transparency (e.g. V-Chat pure green {0, 255, 0}).
    std::vector<uint8_t> to_rgba(std::optional<uint8_t> transparent_index = std::nullopt,
                                 std::optional<RGB> colour_key = std::nullopt) const;
};

struct RgbaImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // 4 bytes per pixel (R, G, B, A)
};

bool has_signature(const uint8_t* data, size_t size);
IndexedImage read(const uint8_t* data, size_t size);
IndexedImage read(const std::vector<uint8_t>& data);
IndexedImage load(const std::string& path);

std::vector<uint8_t> write(const IndexedImage& image, std::optional<int> dpi = std::nullopt);
void save(const IndexedImage& image, const std::string& path, std::optional<int> dpi = std::nullopt);

// General PNG decoder (supports 8-bit indexed, RGB, RGBA, grayscale, grayscale+alpha)
// for optional modern HD texture and avatar packs (32-bit PNG with real alpha).
RgbaImage read_rgba(const uint8_t* data, size_t size);
RgbaImage read_rgba(const std::vector<uint8_t>& data);
RgbaImage load_rgba(const std::string& path);

} // namespace vchat::png8
