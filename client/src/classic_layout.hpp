// OpenVChat SDL3 Client — where everything is in the Classic window: V-Chat 2.0's client area, measured from docs/images/vchat20-interop-duggan-wave.png.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace openvchat {

struct Pane {
    int x, y, w, h;
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + w && py < y + h;
    }
};

struct ClassicLayout {
    float scale;
    Pane toolbar, transcript, world, members, compose, status;

    Pane divider() const {
        const int y = transcript.y + transcript.h;
        return {transcript.x, y, transcript.w, world.y - y};
    }

    // Preserve the original status field when possible. Wider fonts can borrow
    // space from the left, keeping room for the connection and Private fields.
    struct MemberField { int left, right; std::string text; };
    template<class Measure>
    MemberField member_field(std::size_t count, Measure text_width) const {
        const auto px = [&](float n) { return int(std::round(n * scale)); };
        const int right = status.w - 12; // resize grip
        const int available = right - px(98) - px(220);
        const auto brief = count ? std::to_string(count) + (count == 1 ? " Member" : " Members")
                                 : std::string("Not connected");
        auto label = count ? brief + " in Conversation" : brief;
        const auto required = [&] { return int(std::ceil(text_width(label))) + 6; };
        if (required() > available) label = brief;
        return {std::min(status.w - px(181), right - required()), right, label};
    }

    // Always use logical window coordinates. Only the renderer converts to pixels.
    static ClassicLayout measure(int width, int height, float requested_scale,
                                 int transcript_height = 0, bool compact = false) {
        const int w = std::max(1, width), h = std::max(1, height);
        const float s = std::clamp(requested_scale, .8f, std::max(.8f, std::min(w / 540.f, h / 360.f)));
        const auto px = [=](int n) { return static_cast<int>(std::round(n * s)); };
        // The native Windows reference has a 21px menu and a 97px chat pane.
        // Stock .220 on Wine uses a 19px menu and keeps 78px across resizes.
        const int menu = px(compact ? 19 : 21), top = px(compact ? 50 : 52);
        const int bottom = h - px(compact ? 18 : 20), left = px(compact ? 4 : 5);
        const int sidebar = std::max(1, w/4 - px(7));
        const int end = w * 3 / 4;
        const int main_w = std::max(1, end - left);
        const int input = bottom - px(compact ? 33 : 34);
        const int chat_top = px(compact ? 54 : 57), overhead = compact ? 61 : 63;
        const int preferred = transcript_height > 0 ? transcript_height : (compact ? 78 : 97);
        // Round shared edges once, especially at 150% where adjacent half
        // pixels otherwise shift the 3D window and the mouse pick coordinates.
        const int limit = std::clamp(int(input / s) - overhead - 150, 40, 600);
        const int logical_height = std::clamp(preferred, 40, limit);
        const int chat_h = px(logical_height), scene_top = px(overhead + logical_height);
        return {s, {0, menu, w, top - menu},
                {left, chat_top, main_w, chat_h},
                {left, scene_top, main_w, std::max(1, input - scene_top - px(compact ? 7 : 5))},
                {w - sidebar + px(2), top + px(2), std::max(1, sidebar - px(4)), std::max(1, bottom - top - px(3))},
                {left, input, main_w, bottom - input}, {0, bottom, w, h - bottom}};
    }
};

} // namespace openvchat
