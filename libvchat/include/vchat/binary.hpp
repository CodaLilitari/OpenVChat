// OpenVChat libvchat — Little-endian binary helpers and bit-exact IEEE-754 storage.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace vchat {

class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Worlds and avatars come from strangers, so nothing in a file may ask for more than it can
// plausibly need. V-Chat's largest texture has 1.2 million pixels and its deepest world nests
// 7 frames; these limits sit far above that and leave room for HD packs (8192 x 8192).
constexpr uint64_t kMaxPicturePixels = 1ull << 26;
constexpr int kMaxFrameDepth = 64;

inline void check_picture_size(uint64_t width, uint64_t height) {
    if (width > kMaxPicturePixels || height > kMaxPicturePixels || width * height > kMaxPicturePixels) {
        throw FormatError("a picture of " + std::to_string(width) + " x " + std::to_string(height) +
                          " is larger than this reader accepts");
    }
}

// Bit-exact IEEE-754 32-bit float. Preserves raw bit patterns (including NaN
// payloads and -0.0) across read/write round-trips.
struct F32 {
    uint32_t bits = 0;

    constexpr F32() = default;

    static constexpr F32 from_bits(uint32_t raw) {
        F32 out;
        out.bits = raw;
        return out;
    }

    static F32 from_float(float v) {
        if (std::isnan(v)) {
            return from_bits(0x7FC00000u);
        }
        uint32_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        return from_bits(raw);
    }

    F32(float v) { *this = from_float(v); }
    F32(double v) { *this = from_float(static_cast<float>(v)); }

    float value() const {
        float v = 0.0f;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    operator float() const { return value(); }

    bool operator==(const F32& other) const { return bits == other.bits; }
    bool operator!=(const F32& other) const { return bits != other.bits; }
};

// Bit-exact IEEE-754 64-bit double.
struct F64 {
    uint64_t bits = 0;

    constexpr F64() = default;

    static constexpr F64 from_bits(uint64_t raw) {
        F64 out;
        out.bits = raw;
        return out;
    }

    static F64 from_double(double v) {
        if (std::isnan(v)) {
            return from_bits(0x7FF8000000000000ull);
        }
        uint64_t raw = 0;
        std::memcpy(&raw, &v, sizeof(raw));
        return from_bits(raw);
    }

    F64(double v) { *this = from_double(v); }

    double value() const {
        double v = 0.0;
        std::memcpy(&v, &bits, sizeof(v));
        return v;
    }

    operator double() const { return value(); }

    bool operator==(const F64& other) const { return bits == other.bits; }
    bool operator!=(const F64& other) const { return bits != other.bits; }
};

class BinaryReader {
public:
    BinaryReader(const uint8_t* data, size_t size, std::string what = "data")
        : data_(data), size_(size), pos_(0), what_(std::move(what)) {}

    explicit BinaryReader(const std::vector<uint8_t>& buf, std::string what = "data")
        : BinaryReader(buf.data(), buf.size(), std::move(what)) {}

    size_t pos() const { return pos_; }
    size_t size() const { return size_; }
    size_t remaining() const { return size_ - pos_; }

    const uint8_t* take(size_t n) {
        if (n > remaining()) {
            throw FormatError(what_ + ": needed " + std::to_string(n) +
                              " bytes at offset " + std::to_string(pos_) +
                              ", but only " + std::to_string(remaining()) + " remain");
        }
        const uint8_t* ptr = data_ + pos_;
        pos_ += n;
        return ptr;
    }

    uint8_t u8() { return take(1)[0]; }

    uint16_t u16() {
        const uint8_t* p = take(2);
        return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    }

    uint32_t u32() {
        const uint8_t* p = take(4);
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }

    uint64_t u64() {
        const uint8_t* p = take(8);
        return static_cast<uint64_t>(p[0]) |
               (static_cast<uint64_t>(p[1]) << 8) |
               (static_cast<uint64_t>(p[2]) << 16) |
               (static_cast<uint64_t>(p[3]) << 24) |
               (static_cast<uint64_t>(p[4]) << 32) |
               (static_cast<uint64_t>(p[5]) << 40) |
               (static_cast<uint64_t>(p[6]) << 48) |
               (static_cast<uint64_t>(p[7]) << 56);
    }

    F32 f32() { return F32::from_bits(u32()); }
    F64 f64() { return F64::from_bits(u64()); }

    std::string str8() {
        uint8_t len = u8();
        const uint8_t* p = take(len);
        return std::string(reinterpret_cast<const char*>(p), len);
    }

private:
    const uint8_t* data_;
    size_t size_;
    size_t pos_;
    std::string what_;
};

class BinaryWriter {
public:
    void reserve(size_t n) { out_.reserve(n); }

    void bytes(const uint8_t* data, size_t n) {
        out_.insert(out_.end(), data, data + n);
    }

    void bytes(const std::vector<uint8_t>& data) {
        out_.insert(out_.end(), data.begin(), data.end());
    }

    void u8(uint8_t v) { out_.push_back(v); }

    void u16(uint16_t v) {
        out_.push_back(static_cast<uint8_t>(v & 0xFFu));
        out_.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    }

    void u32(uint32_t v) {
        out_.push_back(static_cast<uint8_t>(v & 0xFFu));
        out_.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out_.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out_.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    }

    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            out_.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
        }
    }

    void f32(F32 v) { u32(v.bits); }
    void f64(F64 v) { u64(v.bits); }

    void str8(const std::string& text, const char* what = "name") {
        if (text.size() > 255) {
            throw FormatError(std::string(what) + " is " + std::to_string(text.size()) +
                              " bytes long; the limit is 255");
        }
        u8(static_cast<uint8_t>(text.size()));
        bytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }

    const std::vector<uint8_t>& data() const { return out_; }
    std::vector<uint8_t> take() { return std::move(out_); }

private:
    std::vector<uint8_t> out_;
};

// File I/O helpers (binary).
std::vector<uint8_t> read_file_bytes(const std::string& path);
void write_file_bytes(const std::string& path, const std::vector<uint8_t>& data);

// Case-folding ASCII helper (matches V-Chat's case-insensitive lookups).
std::string ascii_lower(const std::string& s);

} // namespace vchat
