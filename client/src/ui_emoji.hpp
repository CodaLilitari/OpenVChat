// OpenVChat SDL3 Client — text fields that take emoji, and the window to pick them from.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#ifdef OPENVCHAT_HAS_IMGUI

#include "config.hpp"

#include <string>
#include <vector>

struct ImGuiInputTextCallbackData;

namespace openvchat {

// Text from people, servers and files, ready for the window: never broken UTF-8, emoji as one letter each.
std::string shown(const std::string& text);

// One line of text to type. Emoji stay whole while it is edited; :black_heart: becomes one.
class EmojiField {
public:
    // Fills the rest of the line but for `right` pixels. True when Enter was pressed.
    bool draw(const char* id, const char* hint, float right);
    bool empty() const { return text_.empty(); }
    bool active() const { return active_; }             // someone types in it
    // What is typed so far, as others can read it.
    std::string text() const;
    void clear();
    // What was typed, as others can read it. The field is empty afterwards and keeps the keyboard.
    std::string take();
    // Puts text where the cursor is or was.
    void insert(const std::string& utf8);
    // Gives it the keyboard, with the cursor where it was, or with everything selected.
    void focus() { focus_ = true; }
    void select_all() { focus_ = select_ = true; }

private:
    static int on_edit(ImGuiInputTextCallbackData* data);

    std::string text_;          // with packed emoji
    int cursor_ = 0;
    int life_ = 0;              // see clear()
    bool active_ = false;
    bool focus_ = false;
    bool select_ = false;
    bool place_cursor_ = false;
};

// A button that opens a window with all emoji. Puts what is picked into the field.
class EmojiPicker {
public:
    // True when a choice was made that is worth saving in the settings (recent ones, skin tone).
    bool draw(const char* id, EmojiField& field, ClientConfig& cfg);
    // As if the button had been clicked.
    void open() { wanted_ = true; }

private:
    void pick(const std::string& chars, EmojiField& field, ClientConfig& cfg);

    bool open_ = false;
    bool wanted_ = false;
    std::string query_;
    std::string found_for_;
    std::vector<size_t> found_;
};

} // namespace openvchat

#endif
