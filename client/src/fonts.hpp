// OpenVChat SDL3 Client — letters for the window: every language the computer has fonts for, and emoji.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#ifdef OPENVCHAT_HAS_IMGUI

struct ImFont;

namespace openvchat::fonts {

// What the windows are written in. Each face has all the languages and the emoji. The original V-Chat uses
// Tahoma and Arial, and so does the Classic window; where they are missing, what is most like them.
enum class Face { Window, Classic, Chat, ChatBold, ChatItalic };
inline constexpr int kFaces = 5;

// Gives ImGui's current context its fonts. Once, before the first frame.
void load();

// Any of them, once they are loaded.
ImFont* face(Face which);

// Before every frame: if letters were missing in the last ones, looks a little further through the
// computer's fonts for one that has them.
void find_missing();

} // namespace openvchat::fonts

#endif
