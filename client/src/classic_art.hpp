// OpenVChat SDL3 Client — the original toolbar's pictures, read from the user's own V-Chat 2.0.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once
#include "classic_layout.hpp"
#include <string>

struct ImDrawList;
namespace openvchat {
// Looks for the original's program in these folders; an import may keep it outside the worlds' tree.
void select_classic_art(const std::string& root, const std::string& binaries);
void clear_classic_art();
// False if there is none: then the caller draws its own.
bool draw_classic_art(ImDrawList*, int slot, Pane bounds, bool disabled, bool compact);
}
