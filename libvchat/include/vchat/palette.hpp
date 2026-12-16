// OpenVChat libvchat — World palettes (world.pal, Microsoft RIFF PAL v0x300).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"
#include "vchat/png8.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vchat::palette {

constexpr size_t kEntries = 256;
constexpr uint16_t kVersion = 0x0300;
constexpr size_t kSystemColours = 10;

struct Palette {
    std::vector<png8::RGB> colours;
    std::vector<uint8_t> flags;
    std::vector<uint8_t> data_extra;
    std::vector<uint8_t> trailing;
    std::optional<uint32_t> riff_size;

    std::vector<uint8_t> index_of(png8::RGB rgb) const;
    std::vector<uint8_t> to_bytes() const;
    void save(const std::string& path) const;
};

// Returns error message if V-Chat 2.0's client would reject this palette, or std::nullopt if valid.
std::optional<std::string> client_problem(const uint8_t* data, size_t size);
std::optional<std::string> client_problem(const std::vector<uint8_t>& data);

Palette read(const uint8_t* data, size_t size);
Palette read(const std::vector<uint8_t>& data);
Palette load(const std::string& path);

} // namespace vchat::palette
