// OpenVChat SDL3 Client — text that crosses the network: UTF-8, CP1252, chat lines and JSON.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace openvchat::text {

// The same text with anything that is not UTF-8 replaced by U+FFFD.
std::string valid_utf8(const std::string& s);

// At most max_bytes of it, without cutting a letter in half.
std::string cut(const std::string& utf8, size_t max_bytes);

// Chat as it goes on the wire. The original V-Chat reads CP1252, so text that fits goes out that
// way and an original client shows it properly; anything else ("Привет", emoji) goes as UTF-8 when
// allowed. Receivers tell the two apart, because CP1252 letters are almost never valid UTF-8.
std::string to_wire(const std::string& utf8, bool allow_utf8);
std::string from_wire(const std::string& bytes);

// One line of chat as pieces of at most max_bytes on the wire, parted at spaces where it can be.
std::vector<std::string> split_for_wire(const std::string& utf8, bool allow_utf8, size_t max_bytes);

// Line breaks, NUL and \x01 (which would forge a CTCP message) become spaces.
std::string one_line(const std::string& s);

// Can this be a nickname or channel in an IRC command without turning into more commands?
bool is_irc_word(const std::string& s);

struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Nested };
    Kind kind = Kind::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
};

// One JSON object. Nested objects and arrays are checked and noted, but not kept.
class JsonObject {
public:
    static std::optional<JsonObject> parse(const std::string& text);

    std::string string(const std::string& key, const std::string& fallback = {}) const;
    std::optional<double> number(const std::string& key) const;
    std::optional<bool> boolean(const std::string& key) const;

private:
    std::map<std::string, JsonValue> values_;
};

// The inside of a JSON string; always valid UTF-8, whatever goes in.
std::string json_escape(const std::string& s);

} // namespace openvchat::text
