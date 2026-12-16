// OpenVChat libvchat — Private avatars (.vwp) codec matching vchathlp.dll.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vchat::vwp {

constexpr uint8_t kMagic = 0x01;
constexpr size_t kKeyLength = 5;
constexpr size_t kMaxPassword = 64;

using Key = std::array<uint8_t, kKeyLength>;

class Keystream {
public:
    Keystream(const uint8_t* seed, size_t len);
    uint8_t next();

private:
    uint32_t state_;
};

uint16_t key_signature(const Key& key);
Key key_from_tick(uint32_t tick);
Key random_key();

std::vector<uint8_t> encode(const uint8_t* png_data, size_t png_size,
                            const std::string& password,
                            std::optional<Key> key = std::nullopt,
                            bool allow_spaces = false);
std::vector<uint8_t> encode(const std::vector<uint8_t>& png,
                            const std::string& password,
                            std::optional<Key> key = std::nullopt,
                            bool allow_spaces = false);

struct DecodedVwp {
    std::vector<uint8_t> png;
    std::string password;
};

DecodedVwp decode(const uint8_t* data, size_t size,
                  std::optional<std::string> password = std::nullopt);
DecodedVwp decode(const std::vector<uint8_t>& data,
                  std::optional<std::string> password = std::nullopt);

std::string read_password(const uint8_t* data, size_t size);
std::string read_password(const std::vector<uint8_t>& data);

uint16_t signature(const uint8_t* data, size_t size);
uint16_t signature(const std::vector<uint8_t>& data);

bool is_private_avatar(const uint8_t* data, size_t size);
bool is_private_avatar(const std::vector<uint8_t>& data);

} // namespace vchat::vwp
