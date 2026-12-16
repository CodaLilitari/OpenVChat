// OpenVChat libvchat — V-Chat 2.0 IRC protocol (X-VCHAT, CTCP quoting, gestures, topic world, CP1252/UTF-8).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/chatproto.hpp"
#include "vchat/vwp.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <random>
#include <sstream>
#include <unordered_map>

namespace vchat::chatproto {

const std::array<const char*, 7> kGestureActions = {
    "waves",
    "smiles",
    "flirts",
    "shrugs",
    "looks sad",
    "is angry",
    "does something silly"
};

namespace {

uint8_t compute_checksum(const uint8_t* data, size_t size) {
    uint32_t sum = 0;
    for (size_t i = 0; i < size; ++i) {
        if (i != 3) sum += data[i];
    }
    return static_cast<uint8_t>(sum & 0xFFu);
}

std::vector<uint8_t> seal_packet(std::vector<uint8_t> body) {
    if (body.size() >= 4) {
        body[3] = compute_checksum(body.data(), body.size());
    }
    return body;
}

// Private-avatar keystream (vchat20.exe 0x00418bd8 seeding, 0x00418c0a stepping).
std::vector<uint8_t> private_keystream(const std::string& nick,
                                       const std::string& channel,
                                       const uint8_t key[2],
                                       size_t count) {
    uint32_t state = 0x11u;
    auto feed = [&](const uint8_t* bytes, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            const int32_t sb = static_cast<int8_t>(bytes[i]);
            state = static_cast<uint32_t>(static_cast<int32_t>(state) + sb);
        }
    };
    feed(reinterpret_cast<const uint8_t*>(nick.data()), nick.size());
    if (!channel.empty()) {
        feed(reinterpret_cast<const uint8_t*>(channel.data()), channel.size());
    }
    feed(key, 2);

    auto step = [&]() -> uint8_t {
        state = state * 0x343FDu + 0x269EC3u;
        return static_cast<uint8_t>((state >> 16) & 0xFFu);
    };
    (void)step();  // First step is thrown away.
    std::vector<uint8_t> out(count);
    for (size_t i = 0; i < count; ++i) {
        out[i] = step();
    }
    return out;
}

std::optional<AvatarNote> parse_avatar_fields(const uint8_t* body, size_t len, bool is_private) {
    if (len < 5) {
        return std::nullopt;
    }
    const uint32_t addr = static_cast<uint32_t>(body[0]) |
                          (static_cast<uint32_t>(body[1]) << 8) |
                          (static_cast<uint32_t>(body[2]) << 16) |
                          (static_cast<uint32_t>(body[3]) << 24);
    size_t nul = 4;
    while (nul < len && body[nul] != 0) {
        ++nul;
    }
    if (nul >= len) {
        return std::nullopt;
    }
    uint16_t extra = 0;
    if (len >= nul + 3) {
        extra = static_cast<uint16_t>(body[nul + 1]) |
                (static_cast<uint16_t>(body[nul + 2]) << 8);
    }
    AvatarNote note;
    note.file.assign(reinterpret_cast<const char*>(body + 4), nul - 4);
    note.address = addr;
    note.extra = extra;
    note.is_private = is_private;
    return note;
}

// Windows-1252 code points for bytes 0x80..0x9F.
constexpr uint32_t kCp1252High[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
};

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

} // namespace

double Place::bearing() const {
    double b = std::fmod(90.0 - static_cast<double>(heading) * 360.0 / 256.0, 360.0);
    if (b < 0.0) b += 360.0;
    return b;
}

uint8_t heading_from_bearing(double bearing_deg) {
    const long long r = std::llround((90.0 - bearing_deg) * 256.0 / 360.0);
    long long m = r % 256;
    if (m < 0) m += 256;
    return static_cast<uint8_t>(m);
}

uint16_t avatar_extra(const std::string& file, const uint8_t* data, size_t size) {
    if (!data || size == 0) {
        return 0;
    }
    const std::string low = ascii_lower(file);
    if (low.size() < 4 || low.compare(low.size() - 4, 4, ".vwp") != 0) {
        return 0;
    }
    return vwp::signature(data, size);
}

uint16_t avatar_extra(const std::string& file, const std::vector<uint8_t>& data) {
    return avatar_extra(file, data.data(), data.size());
}

std::vector<uint8_t> encode_place(const Place& place) {
    BinaryWriter w;
    w.u8(kTypePlace);
    w.u8(kVersion);
    w.u8(static_cast<uint8_t>('U'));
    w.u8(0);
    w.f32(F32::from_float(place.x));
    w.f32(F32::from_float(place.y));
    w.f32(F32::from_float(place.z));
    w.u8(place.heading);
    return seal_packet(w.take());
}

std::vector<uint8_t> encode_avatar(const AvatarNote& note,
                                   const std::string& nick,
                                   const std::string& channel,
                                   std::optional<std::array<uint8_t, 2>> key_opt) {
    if (note.file.find('\0') != std::string::npos) {
        throw FormatError("an avatar file name cannot hold a NUL");
    }
    BinaryWriter body_w;
    body_w.u32(note.address);
    body_w.bytes(reinterpret_cast<const uint8_t*>(note.file.data()), note.file.size());
    body_w.u8(0);
    body_w.u16(note.extra);
    const auto body = body_w.take();

    if (!note.is_private) {
        BinaryWriter w;
        w.u8(kTypePublicAvatar);
        w.u8(kVersion);
        w.u8(static_cast<uint8_t>('U'));
        w.u8(0);
        w.bytes(body);
        return seal_packet(w.take());
    }

    if (nick.empty()) {
        throw FormatError("a private avatar needs the sender's nick (and channel) for its keystream");
    }

    std::array<uint8_t, 2> key{};
    if (key_opt.has_value()) {
        key = *key_opt;
    } else {
        std::random_device rd;
        std::uniform_int_distribution<int> dist(1, 254);
        key[0] = static_cast<uint8_t>(dist(rd));
        key[1] = static_cast<uint8_t>(dist(rd));
    }
    if (key[0] < 1 || key[0] > 254 || key[1] < 1 || key[1] > 254) {
        throw FormatError("a private avatar's key is two bytes, each 1 to 254");
    }

    const auto stream = private_keystream(nick, channel, key.data(), body.size());
    BinaryWriter w;
    w.u8(kTypePrivateAvatar);
    w.u8(kVersion);
    w.u8(static_cast<uint8_t>('U'));
    w.u8(0);
    for (size_t i = 0; i < body.size(); ++i) {
        w.u8(static_cast<uint8_t>(body[i] ^ stream[i]));
    }
    w.u8(key[0]);
    w.u8(key[1]);
    return seal_packet(w.take());
}

std::optional<Message> decode(const uint8_t* data, size_t size,
                              const std::string& nick,
                              const std::string& channel) {
    if (size < 4 || data[2] != static_cast<uint8_t>('U') || compute_checksum(data, size) != data[3]) {
        return std::nullopt;
    }
    if (std::abs(static_cast<int>(data[1]) - static_cast<int>(kVersion)) >= 10) {
        return std::nullopt;
    }
    const uint8_t kind = data[0];
    if (kind == kTypePlace) {
        if (size <= 16) {
            return std::nullopt;
        }
        BinaryReader r(data + 4, 12, "place");
        const float x = r.f32().value();
        const float y = r.f32().value();
        const float z = r.f32().value();
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            return std::nullopt;
        }
        return Message{Place{x, y, z, data[16]}};
    }
    if (kind == kTypePublicAvatar) {
        auto parsed = parse_avatar_fields(data + 4, size - 4, false);
        if (!parsed.has_value()) return std::nullopt;
        return Message{*parsed};
    }
    if (kind == kTypePrivateAvatar) {
        if (nick.empty() || size < 7) {
            return Message{AvatarNote{"", 0, 0, true}};
        }
        const size_t body_len = size - 6;
        const uint8_t key[2] = {data[size - 2], data[size - 1]};
        const auto stream = private_keystream(nick, channel, key, body_len);
        std::vector<uint8_t> plain(body_len);
        for (size_t i = 0; i < body_len; ++i) {
            plain[i] = static_cast<uint8_t>(data[4 + i] ^ stream[i]);
        }
        auto parsed = parse_avatar_fields(plain.data(), plain.size(), true);
        if (parsed.has_value()) {
            return Message{*parsed};
        }
        return Message{AvatarNote{"", 0, 0, true}};
    }
    return std::nullopt;
}

std::optional<Message> decode(const std::vector<uint8_t>& data,
                              const std::string& nick,
                              const std::string& channel) {
    return decode(data.data(), data.size(), nick, channel);
}

std::vector<uint8_t> quote(const uint8_t* data, size_t size) {
    // Pass 1: CTCP-level quoting (\ -> \\, 0x01 -> \a)
    std::vector<uint8_t> ctcp_q;
    ctcp_q.reserve(size + 16);
    for (size_t i = 0; i < size; ++i) {
        const uint8_t b = data[i];
        if (b == '\\') {
            ctcp_q.push_back('\\');
            ctcp_q.push_back('\\');
        } else if (b == 0x01u) {
            ctcp_q.push_back('\\');
            ctcp_q.push_back('a');
        } else {
            ctcp_q.push_back(b);
        }
    }
    // Pass 2: low-level quoting (NUL, LF, CR, 0x10 -> 0x10 + 0/n/r/0x10)
    std::vector<uint8_t> out;
    out.reserve(ctcp_q.size() + 16);
    for (uint8_t b : ctcp_q) {
        if (b == 0x00u) {
            out.push_back(0x10u);
            out.push_back('0');
        } else if (b == 0x0Au) {
            out.push_back(0x10u);
            out.push_back('n');
        } else if (b == 0x0Du) {
            out.push_back(0x10u);
            out.push_back('r');
        } else if (b == 0x10u) {
            out.push_back(0x10u);
            out.push_back(0x10u);
        } else {
            out.push_back(b);
        }
    }
    return out;
}

std::vector<uint8_t> quote(const std::vector<uint8_t>& data) {
    return quote(data.data(), data.size());
}

std::vector<uint8_t> unquote(const uint8_t* data, size_t size) {
    // Pass 1: undo low-level quoting
    std::vector<uint8_t> low;
    low.reserve(size);
    for (size_t i = 0; i < size; ) {
        const uint8_t b = data[i];
        if (b == 0x10u && i + 1 < size) {
            const uint8_t nxt = data[i + 1];
            if (nxt == '0') low.push_back(0x00u);
            else if (nxt == 'n') low.push_back(0x0Au);
            else if (nxt == 'r') low.push_back(0x0Du);
            else if (nxt == 0x10u) low.push_back(0x10u);
            else low.push_back(nxt);
            i += 2;
        } else {
            low.push_back(b);
            ++i;
        }
    }
    // Pass 2: undo CTCP-level quoting
    std::vector<uint8_t> out;
    out.reserve(low.size());
    for (size_t i = 0; i < low.size(); ) {
        const uint8_t b = low[i];
        if (b == '\\' && i + 1 < low.size()) {
            const uint8_t nxt = low[i + 1];
            out.push_back((nxt == 'a') ? static_cast<uint8_t>(0x01u) : nxt);
            i += 2;
        } else {
            out.push_back(b);
            ++i;
        }
    }
    return out;
}

std::vector<uint8_t> unquote(const std::vector<uint8_t>& data) {
    return unquote(data.data(), data.size());
}

std::vector<uint8_t> ctcp(const std::string& tag, const uint8_t* data, size_t size) {
    std::vector<uint8_t> body(tag.begin(), tag.end());
    if (data && size > 0) {
        body.push_back(' ');
        body.insert(body.end(), data, data + size);
    }
    const auto q = quote(body);
    std::vector<uint8_t> out;
    out.reserve(q.size() + 2);
    out.push_back(0x01u);
    out.insert(out.end(), q.begin(), q.end());
    out.push_back(0x01u);
    return out;
}

std::vector<uint8_t> ctcp(const std::string& tag, const std::vector<uint8_t>& data) {
    return ctcp(tag, data.data(), data.size());
}

std::optional<CtcpSplit> split_ctcp(const uint8_t* data, size_t size) {
    if (size < 2 || data[0] != 0x01u) {
        return std::nullopt;
    }
    const size_t inner_len = (data[size - 1] == 0x01u) ? (size - 2) : (size - 1);
    const auto inner = unquote(data + 1, inner_len);
    auto sp = std::find(inner.begin(), inner.end(), static_cast<uint8_t>(' '));
    CtcpSplit res;
    res.tag.assign(inner.begin(), sp);
    for (char& ch : res.tag) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    if (sp != inner.end()) {
        res.data.assign(sp + 1, inner.end());
    }
    return res;
}

std::optional<CtcpSplit> split_ctcp(const std::vector<uint8_t>& data) {
    return split_ctcp(data.data(), data.size());
}

std::optional<std::string> gesture_action(const std::string& name) {
    size_t s = 0, e = name.size();
    while (s < e && std::isspace(static_cast<unsigned char>(name[s]))) ++s;
    while (e > s && std::isspace(static_cast<unsigned char>(name[e - 1]))) --e;
    const std::string low = ascii_lower(name.substr(s, e - s));

    for (const char* act : kGestureActions) {
        if (low == act) return std::string(act);
    }
    static const std::unordered_map<std::string, std::string> kMap = {
        {"wave", "waves"},
        {"happy", "smiles"},
        {"smile", "smiles"},
        {"flirt", "flirts"},
        {"shrug", "shrugs"},
        {"sad", "looks sad"},
        {"angry", "is angry"},
        {"silly", "does something silly"}
    };
    auto it = kMap.find(low);
    if (it != kMap.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<std::string> topic_world(const std::string& topic) {
    if (topic.empty()) return std::nullopt;
    const size_t mark = topic.find("v:{");
    if (mark == std::string::npos) return std::nullopt;
    std::istringstream iss(topic.substr(mark + 3));
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(tok);
    }
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (ascii_lower(tokens[i]) == "-a") {
            std::string world = tokens[i + 1];
            while (!world.empty() && world.back() == '}') {
                world.pop_back();
            }
            size_t s = 0, e = world.size();
            while (s < e && std::isspace(static_cast<unsigned char>(world[s]))) ++s;
            while (e > s && std::isspace(static_cast<unsigned char>(world[e - 1]))) --e;
            world = world.substr(s, e - s);
            if (world.empty()) return std::nullopt;
            // Real V-Chat 2.0 channels commonly put a world.adf URL in `-a`, e.g.
            // `v:{-a http://msvchat.github.io/vchat/worlds/lobby/world.adf}`.
            // Normalize such URLs/paths to the world's folder segment (`lobby`).
            std::string path = world;
            const size_t scheme = path.find("://");
            if (scheme != std::string::npos) {
                const size_t slash = path.find('/', scheme + 3);
                path = (slash != std::string::npos) ? path.substr(slash + 1) : std::string();
            }
            const size_t q = path.find_first_of("?#");
            if (q != std::string::npos) path.resize(q);
            std::vector<std::string> parts;
            std::string cur;
            for (char ch : path) {
                if (ch == '/' || ch == '\\') {
                    if (!cur.empty()) { parts.push_back(cur); cur.clear(); }
                } else {
                    cur.push_back(ch);
                }
            }
            if (!cur.empty()) parts.push_back(cur);
            if (!parts.empty() && ascii_lower(parts.back()) == "world.adf") {
                parts.pop_back();
            }
            if (scheme != std::string::npos || world.find('/') != std::string::npos || world.find('\\') != std::string::npos) {
                if (!parts.empty()) return parts.back();
                return std::nullopt;
            }
            return world;
        }
    }
    return std::nullopt;
}

std::string cp1252_to_utf8(const std::string& cp1252) {
    std::string out;
    out.reserve(cp1252.size() * 2);
    for (unsigned char b : cp1252) {
        if (b < 0x80u) {
            out.push_back(static_cast<char>(b));
        } else if (b < 0xA0u) {
            append_utf8(out, kCp1252High[b - 0x80u]);
        } else {
            append_utf8(out, b);
        }
    }
    return out;
}

bool is_valid_utf8(const std::string& s) {
    const auto* p = reinterpret_cast<const uint8_t*>(s.data());
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t c = p[i];
        if (c < 0x80u) {
            ++i;
        } else if ((c & 0xE0u) == 0xC0u) {
            if (i + 1 >= s.size() || (p[i + 1] & 0xC0u) != 0x80u) return false;
            const uint32_t cp = ((c & 0x1Fu) << 6) | (p[i + 1] & 0x3Fu);
            if (cp < 0x80u) return false;
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u) {
            if (i + 2 >= s.size() || (p[i + 1] & 0xC0u) != 0x80u || (p[i + 2] & 0xC0u) != 0x80u) return false;
            const uint32_t cp = ((c & 0x0Fu) << 12) | ((p[i + 1] & 0x3Fu) << 6) | (p[i + 2] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) return false;
            i += 3;
        } else if ((c & 0xF8u) == 0xF0u) {
            if (i + 3 >= s.size() || (p[i + 1] & 0xC0u) != 0x80u ||
                (p[i + 2] & 0xC0u) != 0x80u || (p[i + 3] & 0xC0u) != 0x80u) return false;
            const uint32_t cp = ((c & 0x07u) << 18) | ((p[i + 1] & 0x3Fu) << 12) |
                                ((p[i + 2] & 0x3Fu) << 6) | (p[i + 3] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::string utf8_to_cp1252(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size());
    const auto* p = reinterpret_cast<const uint8_t*>(utf8.data());
    size_t i = 0;
    while (i < utf8.size()) {
        uint32_t cp = '?';
        const uint8_t c = p[i];
        if (c < 0x80u) {
            cp = c;
            ++i;
        } else if ((c & 0xE0u) == 0xC0u && i + 1 < utf8.size() && (p[i + 1] & 0xC0u) == 0x80u) {
            cp = ((c & 0x1Fu) << 6) | (p[i + 1] & 0x3Fu);
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < utf8.size() &&
                   (p[i + 1] & 0xC0u) == 0x80u && (p[i + 2] & 0xC0u) == 0x80u) {
            cp = ((c & 0x0Fu) << 12) | ((p[i + 1] & 0x3Fu) << 6) | (p[i + 2] & 0x3Fu);
            i += 3;
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < utf8.size() &&
                   (p[i + 1] & 0xC0u) == 0x80u && (p[i + 2] & 0xC0u) == 0x80u && (p[i + 3] & 0xC0u) == 0x80u) {
            cp = ((c & 0x07u) << 18) | ((p[i + 1] & 0x3Fu) << 12) |
                 ((p[i + 2] & 0x3Fu) << 6) | (p[i + 3] & 0x3Fu);
            i += 4;
        } else {
            ++i;
        }

        if (cp < 0x80u || (cp >= 0xA0u && cp <= 0xFFu)) {
            out.push_back(static_cast<char>(cp));
        } else {
            bool matched = false;
            for (size_t k = 0; k < 32; ++k) {
                if (kCp1252High[k] == cp) {
                    out.push_back(static_cast<char>(0x80u + k));
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                out.push_back('?');
            }
        }
    }
    return out;
}

} // namespace vchat::chatproto
