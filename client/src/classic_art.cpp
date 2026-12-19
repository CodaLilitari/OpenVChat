// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "classic_art.hpp"

#if defined(_WIN32) && defined(OPENVCHAT_HAS_IMGUI)
#include <windows.h>
#include <wincrypt.h>
#include <imgui.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <vector>

namespace openvchat {
namespace {
// Only the user's own, byte-identical 2.0.0.220 installation is supported.
// Read the three 4-bit DIB strips as data without loading executable code.
// File offsets are specific to this SHA-256. No artwork is stored on disk.
constexpr std::array<BYTE,32> stock = {
    0x59,0xe0,0x75,0x2f,0x96,0x87,0x16,0xfc,0xdf,0xe4,0x02,0xa2,0xa6,0x36,0x32,0xdf,
    0xe7,0xb6,0x22,0x07,0xad,0x3e,0xf4,0xf3,0x8f,0xdb,0xcc,0x62,0x43,0xb5,0xd4,0x12
};
struct Strip { int offset, width, start, count; };
constexpr Strip strips[] = {
    {497952, 205, 0, 12}, // RT_BITMAP 129, main toolbar
    {496104,  67,12,  4}, // RT_BITMAP 148, compose
    {496824, 119,16,  7}  // RT_BITMAP 150, gestures
};
struct Artwork {
    std::string root, binaries;
    bool loaded = false;
    ImU32 icons[23][17][17]{};
};
thread_local Artwork art;

bool load_strip_file(const std::filesystem::path& dir) {
    std::ifstream in(dir / "vchat20.exe", std::ios::binary | std::ios::ate);
    if (!in || in.tellg() != 548352) return false;
    std::vector<BYTE> data(548352);
    if (!in.seekg(0).read(reinterpret_cast<char*>(data.data()), data.size())) return false;
    std::array<BYTE,32> digest{};
    DWORD length = static_cast<DWORD>(digest.size());
    if (!CryptHashCertificate2(L"SHA256", 0, nullptr, data.data(), static_cast<DWORD>(data.size()),
                               digest.data(), &length) || digest != stock) return false;
    for (const auto& s : strips) {
        const BYTE* palette = data.data() + s.offset + 40;
        const int stride = ((s.width + 7) / 8) * 4;
        for (int y=0; y<17; ++y) {
            const BYTE* row = palette + 64 + (16-y)*stride;
            for (int i=0; i<s.count*17; ++i) {
                const int idx = i >= s.width ? 7 : (row[i/2] >> ((i%2) ? 0 : 4)) & 15;
                const BYTE* c = palette + 4*idx;
                art.icons[s.start+i/17][y][i%17] = idx == 7 ? 0 : IM_COL32(c[2],c[1],c[0],255);
            }
        }
    }
    return true;
}

// Treat an unavailable or unrepresentable folder like a missing file. Do not
// search the launch directory, the system PATH or any unrelated installation.
bool try_folder(const std::string& path, bool child = false) {
    if (path.empty()) return false;
    try {
        auto dir = std::filesystem::u8path(path);
        if (child) dir /= "Binaries";
        return load_strip_file(dir);
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}
}

void clear_classic_art() {
    art.loaded = false;
    art.root.clear();
    art.binaries.clear();
}

void select_classic_art(const std::string& root, const std::string& binaries) {
    if (art.root == root && art.binaries == binaries) return;
    art.root = root;
    art.binaries = binaries;
    art.loaded = try_folder(root) ||
                 (binaries != root && try_folder(binaries)) ||
                 try_folder(root, true);
}

bool draw_classic_art(ImDrawList* dl, int slot, Pane r, bool disabled, bool compact) {
    if (!art.loaded || slot < 0 || slot >= 23) return false;
    const float scale = r.w / 24.f;
    auto p = [&](int x, int y, int delta) {
        return ImVec2(r.x + std::round((x+3)*scale) + delta, r.y + std::round((y+3)*scale) + delta);
    };
    // Common Controls remaps the DIB's standard gray to the button shadow.
    const ImU32 shade = compact ? IM_COL32(166,166,166,255) : IM_COL32(160,160,160,255);
    // Combine adjacent pixels, keeping edges crisp at fractional UI scales.
    for (int pass = disabled ? 1 : 0; pass >= 0; --pass) {
        for (int y=0; y<17; ++y) {
            const auto& row = art.icons[slot][y];
            for (int x=0; x<17;) {
                const int begin = x;
                const auto color = row[x++];
                while (x<17 && row[x]==color) ++x;
                if (!color || (disabled && color==IM_COL32_WHITE)) continue;
                const auto tint = pass ? IM_COL32_WHITE : shade;
                const auto mapped = color == IM_COL32(128,128,128,255) ? shade : color;
                dl->AddRectFilled(p(begin,y,pass), p(x,y+1,pass), disabled ? tint : mapped);
            }
        }
    }
    return true;
}
}
#else
namespace openvchat {
void clear_classic_art() {}
void select_classic_art(const std::string&, const std::string&) {}
bool draw_classic_art(ImDrawList*, int, Pane, bool, bool) { return false; }
}
#endif
