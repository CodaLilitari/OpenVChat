// OpenVChat libvchat — World palettes (world.pal, Microsoft RIFF PAL v0x300).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/palette.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace vchat::palette {

namespace {

uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

std::vector<uint8_t> Palette::index_of(png8::RGB rgb) const {
    std::vector<uint8_t> found;
    for (size_t i = 0; i < colours.size() && i < 256; ++i) {
        if (colours[i] == rgb) {
            found.push_back(static_cast<uint8_t>(i));
        }
    }
    return found;
}

std::vector<uint8_t> Palette::to_bytes() const {
    if (colours.size() != kEntries) {
        throw FormatError("V-Chat needs exactly 256 colours, not " + std::to_string(colours.size()));
    }
    BinaryWriter body;
    body.u16(kVersion);
    body.u16(static_cast<uint16_t>(kEntries));
    for (size_t i = 0; i < kEntries; ++i) {
        body.u8(colours[i].r);
        body.u8(colours[i].g);
        body.u8(colours[i].b);
        body.u8(i < flags.size() ? flags[i] : 0);
    }
    body.bytes(data_extra);
    const auto& body_bytes = body.data();

    BinaryWriter chunk;
    const char data_tag[4] = {'d', 'a', 't', 'a'};
    chunk.bytes(reinterpret_cast<const uint8_t*>(data_tag), 4);
    chunk.u32(static_cast<uint32_t>(body_bytes.size()));
    chunk.bytes(body_bytes);
    chunk.bytes(trailing);
    const auto& chunk_bytes = chunk.data();

    const uint32_t size = riff_size.value_or(static_cast<uint32_t>(4 + chunk_bytes.size()));
    BinaryWriter out;
    const char riff_tag[4] = {'R', 'I', 'F', 'F'};
    const char pal_tag[4] = {'P', 'A', 'L', ' '};
    out.bytes(reinterpret_cast<const uint8_t*>(riff_tag), 4);
    out.u32(size);
    out.bytes(reinterpret_cast<const uint8_t*>(pal_tag), 4);
    out.bytes(chunk_bytes);
    return out.take();
}

void Palette::save(const std::string& path) const {
    write_file_bytes(path, to_bytes());
}

std::optional<std::string> client_problem(const uint8_t* data, size_t size) {
    if (size < 24 ||
        std::memcmp(data, "RIFF", 4) != 0 ||
        std::memcmp(data + 8, "PAL ", 4) != 0 ||
        std::memcmp(data + 12, "data", 4) != 0) {
        return "not a RIFF palette with its data chunk first";
    }
    const uint16_t version = read_le16(data + 20);
    const uint16_t count = read_le16(data + 22);
    if (version != kVersion) {
        std::ostringstream oss;
        oss << "palette version 0x" << std::hex << version << "; V-Chat needs 0x300";
        return oss.str();
    }
    if (count != kEntries) {
        return std::to_string(count) + " entries; V-Chat needs exactly 256";
    }
    if (size < 24 + 4 * kEntries) {
        return "the file is cut short";
    }
    return std::nullopt;
}

std::optional<std::string> client_problem(const std::vector<uint8_t>& data) {
    return client_problem(data.data(), data.size());
}

Palette read(const uint8_t* data, size_t size) {
    if (auto problem = client_problem(data, size)) {
        throw FormatError(*problem);
    }
    Palette pal;
    pal.colours.resize(kEntries);
    pal.flags.resize(kEntries);
    for (size_t i = 0; i < kEntries; ++i) {
        const size_t off = 24 + 4 * i;
        pal.colours[i] = png8::RGB{data[off + 0], data[off + 1], data[off + 2]};
        pal.flags[i] = data[off + 3];
    }
    const uint32_t data_chunk_len = read_le32(data + 16);
    const size_t entries_end = 24 + 4 * kEntries;
    const size_t chunk_end = std::min<size_t>(size, static_cast<size_t>(20) + data_chunk_len);
    const size_t split = std::max(entries_end, chunk_end);
    if (split > entries_end) {
        pal.data_extra.assign(data + entries_end, data + split);
    }
    if (split < size) {
        pal.trailing.assign(data + split, data + size);
    }
    const uint32_t rsize = read_le32(data + 4);
    if (rsize != size - 8) {
        pal.riff_size = rsize;
    }
    return pal;
}

Palette read(const std::vector<uint8_t>& data) {
    return read(data.data(), data.size());
}

Palette load(const std::string& path) {
    return read(read_file_bytes(path));
}

} // namespace vchat::palette
