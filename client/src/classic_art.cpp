// OpenVChat SDL3 Client — the original toolbar's pictures, read from the user's own V-Chat 2.0.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "classic_art.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#include "originals_setup.hpp"
#include "vchat/worldfolder.hpp"
#include <imgui.h>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

namespace openvchat {
namespace {
// Only the user's own, byte-identical 2.0.0.220 program is supported: the offsets below are places in this
// very file. It is read as data and never run, and nothing of it is stored.
constexpr const char* kStock = "59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412";
constexpr size_t kStockSize = 548352;
struct Strip { size_t offset; int width, start, count; };       // pictures of 17 x 17, in 16 colours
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
Artwork art;

bool load_strips(const std::string& dir) {
    const auto path = vchat::worldfolder::find_child_ci(dir, "vchat20.exe");
    if (!path) return false;
    std::error_code ec;
    if (std::filesystem::file_size(*path, ec) != kStockSize || ec) return false;
    std::ifstream in(*path, std::ios::binary);
    std::vector<uint8_t> data(kStockSize);
    if (!in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())) ||
        sha256_hex(data.data(), data.size()) != kStock) return false;
    for (const auto& s : strips) {
        const uint8_t* palette = data.data() + s.offset + 40;
        const int stride = ((s.width + 7) / 8) * 4;
        for (int y=0; y<17; ++y) {
            const uint8_t* row = palette + 64 + (16-y)*stride;
            for (int i=0; i<s.count*17; ++i) {
                const int idx = i >= s.width ? 7 : (row[i/2] >> ((i%2) ? 0 : 4)) & 15;
                const uint8_t* c = palette + 4*idx;
                art.icons[s.start+i/17][y][i%17] = idx == 7 ? 0 : IM_COL32(c[2],c[1],c[0],255);
            }
        }
    }
    return true;
}

// A folder that is missing or cannot be read is like one without the file. Nothing else is searched, such as
// the folder we were started in or another installation.
bool try_folder(const std::string& path, bool child = false) {
    if (path.empty()) return false;
    try {
        return load_strips(child ? vchat::worldfolder::find_child_ci(path, "Binaries").value_or("") : path);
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
