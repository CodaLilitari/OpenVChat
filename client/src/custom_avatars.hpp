// OpenVChat SDL3 Client — public avatar sheets installed alongside a local OpenVChat profile.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "text.hpp"
#include "vchat/avatar.hpp"
#include "vchat/letters.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <zlib.h>

namespace openvchat::custom {
namespace fs = std::filesystem;

// Only this leaf is advertised to the room. Never derive a local path from
// unchecked peer input. Keep device names and path separators out on all OSes.
// Letters may be of any language.
inline bool public_name(const std::string& leaf) {
    if (leaf.size() < 5 || leaf.size() > 64 || text::valid_utf8(leaf) != leaf) return false;
    const auto lower = vchat::letters::lower(leaf);
    if (lower.substr(lower.size() - 4) != ".png") return false;
    const auto name = lower.substr(0, lower.size() - 4);
    if (name.front() == ' ' || name.back() == ' ' || name == "con" || name == "prn" ||
        name == "aux" || name == "nul" || name == "default") return false;
    if (name.size() == 4 && (name.substr(0, 3) == "com" || name.substr(0, 3) == "lpt") &&
        name[3] >= '0' && name[3] <= '9') return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return static_cast<unsigned char>(c) >= 0x80 || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == ' ' || c == '-' || c == '_';
    });
}

inline fs::path library(const std::string& profile) {
    return profile.empty() ? fs::path{} : fs::path(profile).parent_path() / "Custom Avatars";
}

inline bool directory(const fs::path& path) {
    std::error_code ec;
    return !path.empty() && fs::is_directory(fs::symlink_status(path, ec));
}

inline std::vector<std::string> names(const fs::path& dir) {
    std::vector<std::string> result;
    if (!directory(dir)) return result;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const auto leaf = it->path().filename().u8string();
        if (public_name(leaf) && fs::is_regular_file(it->symlink_status(ec))) result.push_back(leaf);
    }
    std::sort(result.begin(), result.end());
    return result;
}

inline fs::path find(const fs::path& dir, const std::string& leaf) {
    if (public_name(leaf)) {
        const auto key = vchat::letters::lower(leaf);
        for (const auto& entry : names(dir))
            if (vchat::letters::lower(entry) == key) return dir / entry;
    }
    return {};
}

struct Sheet {
    std::string name;
    std::vector<uint8_t> bytes;
    vchat::png8::IndexedImage image;
};

// Check the dimensions and cap the expanded IDAT before calling the general
// PNG decoder. A 128 by 2560 non-interlaced sheet has exactly 2560 filter
// bytes plus 327680 palette indices regardless of the on-disk file size.
inline void check_strip(const std::vector<uint8_t>& data) {
    if (!vchat::png8::has_signature(data.data(), data.size()))
        throw vchat::FormatError("Choose a public PNG exported by Studio.");
    const auto number = [&](size_t i) {
        return (uint32_t(data[i]) << 24) | (uint32_t(data[i+1]) << 16) |
               (uint32_t(data[i+2]) << 8) | data[i+3];
    };
    std::vector<uint8_t> compressed;
    for (size_t i = 8; ; ) {
        if (data.size() - i < 12 || number(i) > data.size() - i - 12)
            throw vchat::FormatError("Incomplete PNG. Export the avatar again.");
        const size_t n = number(i);
        const std::string type(data.begin()+i+4, data.begin()+i+8);
        if (i == 8 || type == "IHDR") {
            if (i != 8 || type != "IHDR" || n != 13 || number(i+8) != vchat::avatar::kWidth ||
                number(i+12) != vchat::avatar::kHeight || data[i+16] != 8 || data[i+17] != 3 ||
                data[i+18] || data[i+19] || data[i+20])
                throw vchat::FormatError("Use a 128 x 2560 indexed PNG with 20 poses. Export the avatar in Studio.");
        } else if (type == "IDAT") {
            compressed.insert(compressed.end(), data.begin()+i+8, data.begin()+i+8+n);
        } else if (type == "IEND") {
            if (n || i+12 != data.size()) throw vchat::FormatError("Unexpected data after PNG image.");
            break;
        }
        i += 12 + n;
    }
    std::vector<uint8_t> scanlines((vchat::avatar::kWidth + 1) * vchat::avatar::kHeight);
    uLongf size = static_cast<uLongf>(scanlines.size());
    if (compressed.empty() || uncompress(scanlines.data(), &size, compressed.data(),
        static_cast<uLong>(compressed.size())) != Z_OK || size != scanlines.size())
        throw vchat::FormatError("Incomplete or oversized PNG image data.");
}

inline Sheet read(const fs::path& path) {
    Sheet sheet;
    sheet.name = path.filename().u8string();
    if (!public_name(sheet.name))
        throw vchat::FormatError("Use a public .png whose name has only letters of any language, numbers, spaces, - or _, "
                                 "and is not too long. Default is reserved.");
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(path, ec)))
        throw vchat::FormatError("File not found. Choose a local PNG file.");
    const auto count = fs::file_size(path, ec);
    if (ec || !count) throw vchat::FormatError("The file is empty or unreadable.");
    if (count > 512 * 1024) throw vchat::FormatError("File exceeds 512 KiB. Export a regular PNG avatar in Studio.");
    sheet.bytes.resize(static_cast<size_t>(count));
    std::ifstream in(path, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(sheet.bytes.data()), std::streamsize(count)) || in.peek() != EOF)
        throw vchat::FormatError("Could not read the file. Check permissions and try again.");
    check_strip(sheet.bytes);
    auto avatar = vchat::avatar::read(sheet.bytes);
    if (avatar.transparent_indices().empty() || avatar.image.alpha)
        throw vchat::FormatError("Use pure green for transparency and no alpha channel. Export a PNG avatar in Studio.");
    if (avatar.image.palette.size() > 256 ||
        *std::max_element(avatar.image.pixels.begin(), avatar.image.pixels.end()) >= avatar.image.palette.size())
        throw vchat::FormatError("Invalid avatar palette.");
    sheet.image = std::move(avatar.image);
    return sheet;
}

inline void install(const fs::path& dir, const Sheet& sheet) {
    if (dir.empty() || !public_name(sheet.name) || sheet.bytes.empty())
        throw vchat::FormatError("No profile or avatar selected.");
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec || !directory(dir)) throw vchat::FormatError("Cannot create the Custom Avatars folder in this profile.");
    if (!find(dir, sheet.name).empty())
        throw vchat::FormatError("Already installed. Remove the old copy first or rename your export.");
    // Write exactly what was previewed, even if the original has since changed.
    const auto dest = dir / sheet.name;
    std::FILE* out = nullptr;
#ifdef _WIN32
    _wfopen_s(&out, dest.c_str(), L"wbx");
#else
    out = std::fopen(dest.c_str(), "wbx");
#endif
    if (!out) throw vchat::FormatError("Could not create a new copy. Check the folder and file permissions.");
    const auto n = std::fwrite(sheet.bytes.data(), 1, sheet.bytes.size(), out);
    if (std::fclose(out) || n != sheet.bytes.size()) {
        fs::remove(dest, ec);
        throw vchat::FormatError("Could not save the entire file. Check available disk space.");
    }
}

inline void remove_copy(const fs::path& dir, const std::string& name) {
    const auto src = find(dir, name);
    if (src.empty()) throw vchat::FormatError("This custom avatar is no longer installed.");
    const auto removed = dir / "Removed";
    fs::create_directory(removed);
    if (!directory(removed)) throw vchat::FormatError("Cannot open the Removed folder.");
    for (int i = 1; i <= 10000; ++i) {
        const auto backup = removed / std::to_string(i);
        if (fs::create_directory(backup)) {
            fs::rename(src, backup / src.filename());
            return;
        }
    }
    throw vchat::FormatError("The Removed folder is full.");
}
} // namespace openvchat::custom
