// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once
#include "classic_layout.hpp"
#include <string>

struct ImDrawList;
namespace openvchat {
// An installer import may keep the original executable outside the worlds tree.
void select_classic_art(const std::string& root, const std::string& binaries);
void clear_classic_art();
bool draw_classic_art(ImDrawList*, int slot, Pane bounds, bool disabled, bool compact);
}
