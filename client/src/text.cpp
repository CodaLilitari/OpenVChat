// OpenVChat SDL3 Client — text that crosses the network: letters, chat lines and JSON.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "text.hpp"

#include "emoji.hpp"
#include "vchat/chatproto.hpp"
#include "vchat/letters.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace openvchat::text {

namespace {

constexpr const char* kReplacement = "\xEF\xBF\xBD";

// The length of the valid UTF-8 letter at s[i], or 0 if there is none.
size_t letter_at(const std::string& s, size_t i) {
    const auto lead = static_cast<unsigned char>(s[i]);
    const size_t n = lead < 0x80u ? 1 : (lead >> 5) == 6u ? 2 : (lead >> 4) == 14u ? 3 : (lead >> 3) == 30u ? 4 : 0;
    if (n == 0 || i + n > s.size()) return 0;
    return n == 1 || vchat::chatproto::is_valid_utf8(s.substr(i, n)) ? n : 0;
}

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : s_(text) {}

    bool object(std::map<std::string, JsonValue>* out, int depth) {
        if (!take('{')) return false;
        if (take('}')) return true;
        do {
            std::string key;
            JsonValue value;
            skip_space();
            if (!quoted(key) || !take(':') || !any(value, depth)) return false;
            if (out) (*out)[key] = std::move(value);
        } while (take(','));
        return take('}');
    }

    bool at_end() {
        skip_space();
        return i_ == s_.size();
    }

private:
    void skip_space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n')) ++i_;
    }

    bool take(char c) {
        skip_space();
        if (i_ >= s_.size() || s_[i_] != c) return false;
        ++i_;
        return true;
    }

    bool word(const char* w) {
        const size_t n = std::char_traits<char>::length(w);
        if (s_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }

    bool any(JsonValue& v, int depth) {
        skip_space();
        if (depth > 32 || i_ >= s_.size()) return false;
        switch (s_[i_]) {
            case '"': v.kind = JsonValue::Kind::String; return quoted(v.string);
            case 't': v.kind = JsonValue::Kind::Bool; v.boolean = true; return word("true");
            case 'f': v.kind = JsonValue::Kind::Bool; return word("false");
            case 'n': return word("null");
            case '{': v.kind = JsonValue::Kind::Nested; return object(nullptr, depth + 1);
            case '[': v.kind = JsonValue::Kind::Nested; return array(depth + 1);
            default: v.kind = JsonValue::Kind::Number; return number(v.number);
        }
    }

    bool array(int depth) {
        if (!take('[')) return false;
        if (take(']')) return true;
        do {
            JsonValue ignored;
            if (!any(ignored, depth)) return false;
        } while (take(','));
        return take(']');
    }

    bool number(double& out) {
        size_t end = i_;
        while (end < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[end])) || s_[end] == '-' ||
                                   s_[end] == '+' || s_[end] == '.' || s_[end] == 'e' || s_[end] == 'E')) ++end;
        if (end == i_ || end - i_ > 64) return false;
        const std::string digits = s_.substr(i_, end - i_);
        char* stop = nullptr;
        out = std::strtod(digits.c_str(), &stop);
        i_ = end;
        return *stop == '\0' && std::isfinite(out);
    }

    bool hex4(uint32_t& out) {
        if (i_ + 4 > s_.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            out = out * 16u + static_cast<uint32_t>(digit);
        }
        return true;
    }

    bool quoted(std::string& out) {
        out.clear();
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20u) return false;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (i_ >= s_.size()) return false;
            switch (s_[i_++]) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800u && cp < 0xDC00u && s_.compare(i_, 2, "\\u") == 0) {
                        // Letters beyond U+FFFF, emoji among them, are written as two halves.
                        const size_t back = i_;
                        uint32_t low = 0;
                        i_ += 2;
                        if (!hex4(low)) return false;
                        if (low >= 0xDC00u && low < 0xE000u) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                        } else {
                            i_ = back;
                        }
                    }
                    if (cp >= 0xD800u && cp < 0xE000u) cp = 0xFFFDu;     // half a letter
                    append_letter(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    const std::string& s_;
    size_t i_ = 0;
};

} // namespace

void append_letter(std::string& out, char32_t letter) {
    const auto cp = static_cast<uint32_t>(letter);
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

std::u32string letters(const std::string& s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const size_t n = letter_at(s, i);
        if (n < 2) {                                        // one byte, or none that makes sense
            out.push_back(n == 1 ? static_cast<char32_t>(s[i]) : U'\uFFFD');
            ++i;
            continue;
        }
        char32_t cp = static_cast<unsigned char>(s[i]) & (0x7Fu >> n);
        for (size_t k = 1; k < n; ++k) cp = cp << 6 | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
        out.push_back(cp);
        i += n;
    }
    return out;
}

std::string valid_utf8(const std::string& s) {
    if (vchat::chatproto::is_valid_utf8(s)) return s;
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size();) {
        if (const size_t n = letter_at(s, i)) {
            out.append(s, i, n);
            i += n;
        } else {
            out += kReplacement;
            ++i;
        }
    }
    return out;
}

std::string cut(const std::string& utf8, size_t max_bytes) {
    if (utf8.size() <= max_bytes) return utf8;
    size_t end = max_bytes;
    while (end > 0 && (static_cast<unsigned char>(utf8[end]) & 0xC0u) == 0x80u) --end;
    return utf8.substr(0, end);
}

std::string to_wire(const std::string& utf8, const WireLetters& l) {
    const auto old_way = [&](int page) -> std::optional<std::string> {
        auto bytes = vchat::letters::encode(utf8, page);
        if (bytes && from_wire(*bytes, l) != utf8) bytes.reset();       // it would be read as something else
        return bytes;
    };
    const int page = l.code_page ? l.code_page : vchat::letters::kWestern;
    if (const auto bytes = old_way(page)) return *bytes;
    if (!l.code_page && l.cyrillic) {
        if (const auto bytes = old_way(vchat::letters::kCyrillic)) return *bytes;
    }
    if (l.utf8) return utf8;
    // The alphabet that loses the least of it, and question marks for the rest.
    const std::u32string plain = text::letters(emoji::as_smileys(utf8));
    std::string best;
    size_t least = plain.size() + 1;
    for (const int one_page : {page, l.code_page ? page : vchat::letters::kCyrillic}) {
        std::string out;
        size_t lost = 0;
        for (const char32_t letter : plain) {
            std::string one;
            append_letter(one, letter);
            const auto bytes = vchat::letters::encode(one, one_page);
            out += bytes.value_or("?");
            lost += !bytes;
        }
        if (lost < least) best = out;
        least = std::min(least, lost);
    }
    return best;
}

std::string from_wire(const std::string& bytes, const WireLetters& l) {
    return vchat::letters::read(bytes, l.code_page, l.cyrillic);
}

std::vector<std::string> split_for_wire(const std::string& utf8_in, const WireLetters& l, size_t max_bytes) {
    // The whole line is written one way, so that a reader never sees it change halfway.
    const std::string utf8 = valid_utf8(utf8_in);
    const std::string wire = to_wire(utf8, l);
    const bool multibyte = wire == utf8;
    const size_t limit = std::max<size_t>(max_bytes, 4);
    std::vector<std::string> out;
    size_t start = 0;
    while (wire.size() - start > limit) {
        size_t end = start + limit;
        while (multibyte && end > start && (static_cast<unsigned char>(wire[end]) & 0xC0u) == 0x80u) --end;
        const size_t space = wire.rfind(' ', end);
        if (space != std::string::npos && space > start + limit / 2) {
            out.push_back(wire.substr(start, space - start));
            start = space + 1;
        } else {
            out.push_back(wire.substr(start, end - start));
            start = end;
        }
    }
    if (start < wire.size()) out.push_back(wire.substr(start));
    return out;
}

std::string language(const std::string& utf8) {
    struct Script { char32_t first, last; const char* language; };
    static constexpr Script kScripts[] = {
        {0x0370, 0x03FF, "el"}, {0x0400, 0x052F, "ru"}, {0x0590, 0x05FF, "he"}, {0x0600, 0x06FF, "ar"},
        {0x0900, 0x097F, "hi"}, {0x0E00, 0x0E7F, "th"}, {0x3040, 0x30FF, "ja"}, {0x4E00, 0x9FFF, "zh"},
        {0xAC00, 0xD7A3, "ko"}};
    size_t counts[std::size(kScripts)] = {}, most = 0;
    bool ukrainian = false, belarusian = false;
    for (const char32_t c : letters(utf8)) {
        for (size_t i = 0; i < std::size(kScripts); ++i) counts[i] += c >= kScripts[i].first && c <= kScripts[i].last;
        ukrainian = ukrainian || c == U'ї' || c == U'є' || c == U'ґ' || c == U'Ї' || c == U'Є' || c == U'Ґ';
        belarusian = belarusian || c == U'ў' || c == U'Ў';
    }
    for (size_t i = 1; i < std::size(kScripts); ++i) most = counts[i] > counts[most] ? i : most;
    if (counts[most] == 0) return "";
    if (counts[6] > 0) return "ja";                     // Japanese has Chinese letters too
    return most == 1 && belarusian ? "be" : most == 1 && ukrainian ? "uk" : kScripts[most].language;
}

std::string one_line(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c == '\r' || c == '\n' || c == '\0' || c == '\x01') c = ' ';
    }
    return out;
}

bool is_irc_word(const std::string& s) {
    if (s.empty() || s.size() > 200 || s[0] == ':') return false;
    return std::none_of(s.begin(), s.end(), [](char c) {
        return static_cast<unsigned char>(c) <= 0x20u || c == ',' || c == '\x7F';
    });
}

std::optional<JsonObject> JsonObject::parse(const std::string& text) {
    JsonObject out;
    JsonReader reader(text);
    if (!vchat::chatproto::is_valid_utf8(text) || !reader.object(&out.values_, 0) || !reader.at_end()) {
        return std::nullopt;
    }
    return out;
}

std::string JsonObject::string(const std::string& key, const std::string& fallback) const {
    const auto it = values_.find(key);
    return it != values_.end() && it->second.kind == JsonValue::Kind::String ? it->second.string : fallback;
}

std::optional<double> JsonObject::number(const std::string& key) const {
    const auto it = values_.find(key);
    if (it == values_.end() || it->second.kind != JsonValue::Kind::Number) return std::nullopt;
    return it->second.number;
}

std::optional<bool> JsonObject::boolean(const std::string& key) const {
    const auto it = values_.find(key);
    if (it == values_.end() || it->second.kind != JsonValue::Kind::Bool) return std::nullopt;
    return it->second.boolean;
}

std::string json_escape(const std::string& s) {
    const std::string clean = valid_utf8(s);
    std::string out;
    out.reserve(clean.size() + 8);
    for (const char c : clean) {
        const auto b = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else if (b < 0x20u) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", b);
            out += buf;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace openvchat::text
