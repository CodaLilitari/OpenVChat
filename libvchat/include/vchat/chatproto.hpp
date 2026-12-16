// OpenVChat libvchat — V-Chat 2.0 IRC protocol (X-VCHAT binary CTCP, quoting, gestures, topic world).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vchat::chatproto {

constexpr uint8_t kVersion = 1;
constexpr uint8_t kTypePlace = 0;
constexpr uint8_t kTypePublicAvatar = 1;
constexpr uint8_t kTypePrivateAvatar = 2;
constexpr const char* kCtcpTag = "X-VCHAT";

extern const std::array<const char*, 7> kGestureActions;

struct Place {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint8_t heading = 64;  // 0 east, 64 north, 128 west, 192 south

    // Compass bearing in degrees: 0 north (+z), 90 east (+x).
    double bearing() const;
};

struct AvatarNote {
    std::string file;
    uint32_t address = 0;
    uint16_t extra = 0;
    bool is_private = false;
};

using Message = std::variant<Place, AvatarNote>;

uint8_t heading_from_bearing(double bearing_deg);

uint16_t avatar_extra(const std::string& file, const uint8_t* data = nullptr, size_t size = 0);
uint16_t avatar_extra(const std::string& file, const std::vector<uint8_t>& data);

std::vector<uint8_t> encode_place(const Place& place);

std::vector<uint8_t> encode_avatar(const AvatarNote& note,
                                   const std::string& nick = "",
                                   const std::string& channel = "",
                                   std::optional<std::array<uint8_t, 2>> key = std::nullopt);

std::optional<Message> decode(const uint8_t* data, size_t size,
                              const std::string& nick = "",
                              const std::string& channel = "");
std::optional<Message> decode(const std::vector<uint8_t>& data,
                              const std::string& nick = "",
                              const std::string& channel = "");

// Two-level CTCP quoting (matches chatwrap.dll 0x100090e0 / 0x10009170 / 0x100091c0).
std::vector<uint8_t> quote(const uint8_t* data, size_t size);
std::vector<uint8_t> quote(const std::vector<uint8_t>& data);
std::vector<uint8_t> unquote(const uint8_t* data, size_t size);
std::vector<uint8_t> unquote(const std::vector<uint8_t>& data);

std::vector<uint8_t> ctcp(const std::string& tag, const uint8_t* data = nullptr, size_t size = 0);
std::vector<uint8_t> ctcp(const std::string& tag, const std::vector<uint8_t>& data);

struct CtcpSplit {
    std::string tag;
    std::vector<uint8_t> data;
};

std::optional<CtcpSplit> split_ctcp(const uint8_t* data, size_t size);
std::optional<CtcpSplit> split_ctcp(const std::vector<uint8_t>& data);

// Gesture action words ("wave" -> "waves", etc.).
std::optional<std::string> gesture_action(const std::string& name);

// Extract world name from channel topic's `v:{-a <world> ...}` block (vchat20.exe 0x00414cff).
std::optional<std::string> topic_world(const std::string& topic);

// UTF-8 <-> CP1252 helpers for modern chat interoperability with classic V-Chat 2.0 clients.
std::string cp1252_to_utf8(const std::string& cp1252);
std::string utf8_to_cp1252(const std::string& utf8);
bool is_valid_utf8(const std::string& s);

} // namespace vchat::chatproto
