// OpenVChat libvchat — CLI utility for differential cross-checks against Python vchatfmt.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/vchat.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string to_hex(const std::vector<uint8_t>& data) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (uint8_t b : data) {
        out.push_back(kHex[(b >> 4) & 0xF]);
        out.push_back(kHex[b & 0xF]);
    }
    return out;
}

std::vector<uint8_t> from_hex(const std::string& hex) {
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    auto nib = [](char c) -> uint8_t {
        if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + c - 'a');
        if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + c - 'A');
        return 0;
    };
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<uint8_t>((nib(hex[i]) << 4) | nib(hex[i + 1])));
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: vchat_tool <cmd> [args...]\n";
        return 2;
    }
    try {
        const std::string cmd = argv[1];
        if (cmd == "wdb-rt" && argc == 4) {
            auto w = vchat::wdb::load(argv[2]);
            w.save(argv[3]);
            return 0;
        }
        if (cmd == "pal-rt" && argc == 4) {
            auto p = vchat::palette::load(argv[2]);
            p.save(argv[3]);
            return 0;
        }
        if (cmd == "hotlinks-rt" && argc == 4) {
            auto links = vchat::hotlinks::load(argv[2]);
            vchat::hotlinks::save(links, argv[3]);
            return 0;
        }
        if (cmd == "gif-dump" && argc == 3) {
            auto g = vchat::gif::load(argv[2]);
            std::cout << g.image.width << " " << g.image.height << " "
                      << g.image.palette.size() << " "
                      << (g.transparent.has_value() ? std::to_string(*g.transparent) : "none") << "\n";
            // FNV-1a 64-bit hash of pixels and palette for fast cross-check
            auto fnv = [](const uint8_t* d, size_t n) {
                uint64_t h = 14695981039346656037ull;
                for (size_t i = 0; i < n; ++i) {
                    h ^= d[i];
                    h *= 1099511628211ull;
                }
                return h;
            };
            std::vector<uint8_t> pal_bytes;
            pal_bytes.reserve(g.image.palette.size() * 3);
            for (const auto& c : g.image.palette) {
                pal_bytes.push_back(c.r); pal_bytes.push_back(c.g); pal_bytes.push_back(c.b);
            }
            std::cout << fnv(g.image.pixels.data(), g.image.pixels.size()) << " "
                      << fnv(pal_bytes.data(), pal_bytes.size()) << "\n";
            return 0;
        }
        if (cmd == "png-dump" && argc == 3) {
            auto img = vchat::png8::load(argv[2]);
            auto fnv = [](const uint8_t* d, size_t n) {
                uint64_t h = 14695981039346656037ull;
                for (size_t i = 0; i < n; ++i) {
                    h ^= d[i];
                    h *= 1099511628211ull;
                }
                return h;
            };
            std::vector<uint8_t> pal_bytes;
            for (const auto& c : img.palette) {
                pal_bytes.push_back(c.r); pal_bytes.push_back(c.g); pal_bytes.push_back(c.b);
            }
            std::cout << img.width << " " << img.height << " "
                      << img.palette.size() << " "
                      << fnv(img.pixels.data(), img.pixels.size()) << " "
                      << fnv(pal_bytes.data(), pal_bytes.size()) << "\n";
            return 0;
        }
        if (cmd == "vwp-encode" && argc == 6) {
            auto png = vchat::read_file_bytes(argv[2]);
            uint32_t tick = static_cast<uint32_t>(std::strtoul(argv[4], nullptr, 10));
            auto enc = vchat::vwp::encode(png, argv[3], vchat::vwp::key_from_tick(tick));
            vchat::write_file_bytes(argv[5], enc);
            std::cout << vchat::vwp::signature(enc) << "\n";
            return 0;
        }
        if (cmd == "timeline") {
            std::cout << to_hex(vchat::avatar::timeline_bytes()) << "\n";
            return 0;
        }
        if (cmd == "chatproto-place" && argc == 6) {
            vchat::chatproto::Place p{
                std::strtof(argv[2], nullptr),
                std::strtof(argv[3], nullptr),
                std::strtof(argv[4], nullptr),
                static_cast<uint8_t>(std::strtoul(argv[5], nullptr, 10))
            };
            std::cout << to_hex(vchat::chatproto::ctcp(
                vchat::chatproto::kCtcpTag, vchat::chatproto::encode_place(p))) << "\n";
            return 0;
        }
        if (cmd == "chatproto-priv-avatar" && argc == 8) {
            vchat::chatproto::AvatarNote n{
                argv[2],
                static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 10)),
                static_cast<uint16_t>(std::strtoul(argv[4], nullptr, 10)),
                true
            };
            auto key_bytes = from_hex(argv[7]);
            std::array<uint8_t, 2> key{key_bytes[0], key_bytes[1]};
            auto raw = vchat::chatproto::encode_avatar(n, argv[5], argv[6], key);
            std::cout << to_hex(vchat::chatproto::ctcp(vchat::chatproto::kCtcpTag, raw)) << "\n";
            return 0;
        }
        std::cerr << "unknown command or wrong arg count: " << cmd << "\n";
        return 2;
    } catch (const std::exception& ex) {
        std::cerr << "error: " << ex.what() << "\n";
        return 1;
    }
}
