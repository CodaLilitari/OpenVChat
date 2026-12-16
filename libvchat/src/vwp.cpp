// OpenVChat libvchat — Private avatars (.vwp) codec matching vchathlp.dll.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/vwp.hpp"

#include <cstring>
#include <random>

namespace vchat::vwp {

namespace {

constexpr uint32_t kSeed = 0x45A353BAu;
constexpr uint32_t kMultiplier = 0x41C64E6Du;
constexpr uint32_t kIncrement = 0x3039u;

uint32_t step_state(uint32_t state) {
    return state * kMultiplier + kIncrement;
}

struct KeyBlock {
    size_t where = 0;
    Key key{};
    std::string secret;
};

KeyBlock parse_key_block(const uint8_t* data, size_t size) {
    if (size < 8) {
        throw FormatError("too short to be a private avatar");
    }
    if (data[0] != kMagic) {
        throw FormatError("not a private avatar: the first byte is not 0x01");
    }
    const size_t where = size / 5;
    if (where + kKeyLength + 2 > size) {
        throw FormatError("the key block is damaged");
    }
    Key key{};
    for (size_t i = 0; i < kKeyLength; ++i) {
        key[i] = data[where + i];
        if (key[i] == 0) {
            throw FormatError("the key block is damaged");
        }
    }
    Keystream stream(key.data(), key.size());
    const uint8_t lo = static_cast<uint8_t>(data[where + 5] ^ stream.next());
    const uint8_t hi = static_cast<uint8_t>(data[where + 6] ^ stream.next());
    const uint16_t length = static_cast<uint16_t>(lo | (static_cast<uint16_t>(hi) << 8));
    if (length > kMaxPassword || where + 7 + length > size) {
        throw FormatError("the key block is damaged");
    }
    std::string secret(length, '\0');
    for (uint16_t i = 0; i < length; ++i) {
        secret[i] = static_cast<char>(data[where + 7 + i] ^ stream.next());
    }
    return KeyBlock{where, key, std::move(secret)};
}

} // namespace

Keystream::Keystream(const uint8_t* seed, size_t len) : state_(kSeed) {
    for (size_t i = 0; i < len; ++i) {
        if (seed[i] == 0) {
            break;
        }
        const int32_t sb = static_cast<int8_t>(seed[i]);
        state_ = static_cast<uint32_t>(static_cast<int32_t>(state_) + sb);
        state_ = (state_ << 7) | (state_ >> 25);
    }
    state_ = step_state(state_);
}

uint8_t Keystream::next() {
    state_ = step_state(state_);
    return static_cast<uint8_t>(state_ & 0xFFu);
}

uint16_t key_signature(const Key& key) {
    Keystream stream(key.data(), key.size());
    (void)stream.next();
    (void)stream.next();
    const uint8_t high = stream.next();
    const uint8_t low = stream.next();
    return static_cast<uint16_t>((static_cast<uint16_t>(high) << 8) | low);
}

Key key_from_tick(uint32_t tick) {
    uint32_t state = tick;
    Key key{};
    for (size_t i = 0; i < kKeyLength; ++i) {
        state = state * 214013u + 2531011u;
        key[i] = static_cast<uint8_t>((((state >> 16) & 0x7FFFu) % 254u) + 1u);
    }
    return key;
}

Key random_key() {
    std::random_device rd;
    std::uniform_int_distribution<int> dist(1, 254);
    Key key{};
    for (size_t i = 0; i < kKeyLength; ++i) {
        key[i] = static_cast<uint8_t>(dist(rd));
    }
    return key;
}

std::vector<uint8_t> encode(const uint8_t* png_data, size_t png_size,
                            const std::string& password,
                            std::optional<Key> key_opt,
                            bool allow_spaces) {
    if (password.empty() || password.size() > kMaxPassword) {
        throw FormatError("a password must be 1 to " + std::to_string(kMaxPassword) + " characters long");
    }
    for (char ch : password) {
        if (ch == '\0') {
            throw FormatError("a password cannot contain a NUL character");
        }
        if (ch == ' ' && !allow_spaces) {
            throw FormatError("Avatar Wizard does not allow spaces in a password");
        }
    }

    const Key key = key_opt.value_or(random_key());
    for (uint8_t b : key) {
        if (b < 1 || b > 254) {
            throw FormatError("the key must be five bytes, each from 1 to 254");
        }
    }

    const size_t block_size = kKeyLength + 2 + password.size();
    std::vector<uint8_t> block(block_size);
    std::memcpy(block.data(), key.data(), kKeyLength);
    Keystream kb_stream(key.data(), key.size());
    const uint16_t plen = static_cast<uint16_t>(password.size());
    block[5] = static_cast<uint8_t>((plen & 0xFFu) ^ kb_stream.next());
    block[6] = static_cast<uint8_t>(((plen >> 8) & 0xFFu) ^ kb_stream.next());
    for (size_t i = 0; i < password.size(); ++i) {
        block[7 + i] = static_cast<uint8_t>(static_cast<uint8_t>(password[i]) ^ kb_stream.next());
    }

    const size_t total = 1 + png_size + block_size;
    const size_t where = total / 5;
    if (where == 0 || where - 1 > png_size) {
        throw FormatError("the image is too small for the layout; private avatars are meant for whole PNG files");
    }

    std::vector<uint8_t> png_seed(password.size() + 1);
    std::memcpy(png_seed.data(), password.data(), password.size());
    png_seed[password.size()] = key[4];
    Keystream png_stream(png_seed.data(), png_seed.size());

    std::vector<uint8_t> out(total);
    size_t pos = 0;
    out[pos++] = kMagic;
    const size_t head_len = where - 1;
    for (size_t i = 0; i < head_len; ++i) {
        out[pos++] = static_cast<uint8_t>(png_data[i] ^ png_stream.next());
    }
    std::memcpy(out.data() + pos, block.data(), block.size());
    pos += block.size();
    for (size_t i = head_len; i < png_size; ++i) {
        out[pos++] = static_cast<uint8_t>(png_data[i] ^ png_stream.next());
    }
    return out;
}

std::vector<uint8_t> encode(const std::vector<uint8_t>& png,
                            const std::string& password,
                            std::optional<Key> key,
                            bool allow_spaces) {
    return encode(png.data(), png.size(), password, key, allow_spaces);
}

DecodedVwp decode(const uint8_t* data, size_t size, std::optional<std::string> password) {
    const KeyBlock kb = parse_key_block(data, size);
    if (password.has_value() && *password != kb.secret) {
        throw FormatError("wrong password");
    }
    std::vector<uint8_t> png_seed(kb.secret.size() + 1);
    std::memcpy(png_seed.data(), kb.secret.data(), kb.secret.size());
    png_seed[kb.secret.size()] = kb.key[4];
    Keystream stream(png_seed.data(), png_seed.size());

    const size_t end = kb.where + 7 + kb.secret.size();
    std::vector<uint8_t> png;
    png.reserve((kb.where - 1) + (size - end));
    for (size_t i = 1; i < kb.where; ++i) {
        png.push_back(static_cast<uint8_t>(data[i] ^ stream.next()));
    }
    for (size_t i = end; i < size; ++i) {
        png.push_back(static_cast<uint8_t>(data[i] ^ stream.next()));
    }
    return DecodedVwp{std::move(png), kb.secret};
}

DecodedVwp decode(const std::vector<uint8_t>& data, std::optional<std::string> password) {
    return decode(data.data(), data.size(), std::move(password));
}

std::string read_password(const uint8_t* data, size_t size) {
    return parse_key_block(data, size).secret;
}

std::string read_password(const std::vector<uint8_t>& data) {
    return read_password(data.data(), data.size());
}

uint16_t signature(const uint8_t* data, size_t size) {
    return key_signature(parse_key_block(data, size).key);
}

uint16_t signature(const std::vector<uint8_t>& data) {
    return signature(data.data(), data.size());
}

bool is_private_avatar(const uint8_t* data, size_t size) {
    try {
        (void)parse_key_block(data, size);
        return true;
    } catch (const FormatError&) {
        return false;
    }
}

bool is_private_avatar(const std::vector<uint8_t>& data) {
    return is_private_avatar(data.data(), data.size());
}

} // namespace vchat::vwp
