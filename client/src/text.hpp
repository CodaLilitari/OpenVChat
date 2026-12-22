// OpenVChat SDL3 Client — text that crosses the network: letters, chat lines and JSON.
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

// Its letters (code points) one by one, and back.
std::u32string letters(const std::string& utf8);
void append_letter(std::string& out, char32_t letter);

// At most max_bytes of it, without cutting a letter in half.
std::string cut(const std::string& utf8, size_t max_bytes);

// How letters travel. The original V-Chat knows only the alphabet of its own Windows, so what fits goes
// out in that, and an original client shows it properly; anything else ("Привет", emoji) goes as UTF-8.
// Receivers tell the two apart, because old letters are almost never valid UTF-8. See vchat/letters.hpp.
struct WireLetters {
    int code_page = 0;          // the old alphabet here; 0: Western, or Cyrillic if it looks like that
    bool utf8 = true;           // false: nobody here reads it, so emoji become smileys and the rest is lost
    bool cyrillic = false;      // people here write Cyrillic the old way
};
std::string to_wire(const std::string& utf8, const WireLetters& letters);
std::string from_wire(const std::string& bytes, const WireLetters& letters = {});

// One line of chat as pieces of at most max_bytes on the wire, parted at spaces where it can be.
std::vector<std::string> split_for_wire(const std::string& utf8, const WireLetters& letters, size_t max_bytes);

// The language whose letters these are, as "ru", if a voice for another one could not read them; or "".
std::string language(const std::string& utf8);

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
