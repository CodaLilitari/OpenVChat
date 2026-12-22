// OpenVChat SDL3 Client — letters for the window: every language the computer has fonts for, and emoji.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#ifdef OPENVCHAT_HAS_IMGUI

namespace openvchat::fonts {

// Gives ImGui's current context its font. Once, before the first frame.
void load();

// Before every frame: if letters were missing in the last ones, looks a little further through the
// computer's fonts for one that has them.
void find_missing();

} // namespace openvchat::fonts

#endif
