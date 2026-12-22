// OpenVChat SDL3 Client — typing in a browser: input methods, emoji panels, pasting and copying.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#if defined(__EMSCRIPTEN__) && defined(OPENVCHAT_HAS_IMGUI)

#include <string>

namespace openvchat::web_text {

// SDL hears the keys. What an input method for Chinese or Japanese makes of them, the computer's emoji
// panel and what is pasted reach only a text field of the page itself, so an invisible one has the focus
// while someone types in the window. begin() before every frame, follow() after it.
void begin();
void follow();

// To the computer's clipboard; SDL has only one of its own there.
void copy(const std::string& utf8);

} // namespace openvchat::web_text

#endif
