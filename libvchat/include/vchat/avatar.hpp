// OpenVChat libvchat — V-Chat 2.0 avatars (20x 128x128 frames) and gesture timelines.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/png8.hpp"
#include "vchat/vwp.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vchat::avatar {

constexpr uint32_t kFrameSize = 128;
constexpr uint32_t kFrameCount = 20;
constexpr uint32_t kWidth = kFrameSize;
constexpr uint32_t kHeight = kFrameSize * kFrameCount;
constexpr png8::RGB kTransparent{0, 255, 0};

enum FrameIndex : int {
    FRONT = 0,
    BACK = 1,
    IDLE_A = 2,
    IDLE_B = 3,
    HAPPY = 4,
    WAVE_A = 5,
    WAVE_B = 6,
    SAD = 7,
    ANGRY = 8,
    SHRUG = 9,
    FLIRT_A = 10,
    FLIRT_B = 11,
    SILLY_1A = 12,
    SILLY_1B = 13,
    SILLY_2A = 14,
    SILLY_2B = 15,
    SILLY_3A = 16,
    SILLY_3B = 17,
    SILLY_4A = 18,
    SILLY_4B = 19,
};

extern const std::array<const char*, kFrameCount> kFrameNames;
extern const std::array<int, kFrameCount> kEditorSlot;

struct GestureStep {
    uint32_t ms = 0;
    int frame = FRONT;
};

struct Gesture {
    std::string name;
    std::vector<GestureStep> steps;

    uint32_t length_ms() const;
    int frame_at(uint32_t ms) const;
};

// All twelve V-Chat 2.0 gestures (matching vchat20.exe @ 0x6EA60 and AvaWiz2.exe @ 0x11B88).
const std::vector<Gesture>& gestures();

// Lookup a gesture by name or action word (e.g. "wave", "waves", "Happy", "silly 1", "silly").
const Gesture* find_gesture(const std::string& name);

// Exact 544-byte gesture timeline table stored in vchat20.exe and AvaWiz2.exe.
std::vector<uint8_t> timeline_bytes();

struct Avatar {
    png8::IndexedImage image;
    std::optional<std::string> password;

    png8::IndexedImage frame(int n) const;
    std::vector<png8::IndexedImage> frames() const;
    std::vector<uint8_t> transparent_indices() const;
    std::vector<std::string> problems() const;
    png8::IndexedImage contact_sheet(int columns = 5) const;
};

Avatar from_frames(const std::vector<png8::IndexedImage>& frames);

Avatar read(const uint8_t* data, size_t size, std::optional<std::string> password = std::nullopt);
Avatar read(const std::vector<uint8_t>& data, std::optional<std::string> password = std::nullopt);
Avatar load(const std::string& path, std::optional<std::string> password = std::nullopt);

std::vector<uint8_t> to_png(const Avatar& av);
void save_png(const Avatar& av, const std::string& path);

std::vector<uint8_t> to_vwp(const Avatar& av, const std::string& password,
                            std::optional<vwp::Key> key = std::nullopt);
void save_vwp(const Avatar& av, const std::string& path, const std::string& password,
              std::optional<vwp::Key> key = std::nullopt);

} // namespace vchat::avatar
