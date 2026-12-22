// OpenVChat SDL3 Client — emoji: finding them in text, their names and their drawings.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace openvchat::emoji {

// One of those that people choose from.
struct Entry {
    size_t group = 0;                   // in groups()
    std::string chars;                  // what goes into the text
    std::vector<std::string> tones;     // the same in five skin tones, light to dark, or nothing
    std::string name;                   // "black heart"
    std::string smiley;                 // ":)", or nothing
    std::vector<std::string> codes;     // "black_heart", for :black_heart:
    std::string other_names;            // in Russian and Ukrainian: "черное сердце|чорне серце"
    std::string words;                  // more to find it by, in all three
};

const std::vector<std::string>& groups();
const std::vector<Entry>& list();
// The numbers in list() of all whose name, codes or words have every word of the query, best first.
std::vector<size_t> search(const std::string& query);

// An emoji can take many letters of text: 👩‍🚀 is three, a flag is two. In the window each is one
// letter instead, from a range that Unicode does not use, so that the font below can draw it whole and
// the cursor steps over it at once. unpacked() gives back the text that others can read.
std::string packed(const std::string& utf8);
std::string unpacked(const std::string& utf8);

// :black_heart: becomes 🖤. Anything else between colons stays.
std::string with_codes_replaced(const std::string& utf8);
// For those who listen: "black heart" instead of 🖤.
std::string spoken(const std::string& utf8);
// For those who cannot see them, such as the original V-Chat: ":)", or ":black_heart:".
std::string as_smileys(const std::string& utf8);

// Letters as the font sees them, packed or not.
enum class Look {
    None,           // no emoji
    Text,           // a sign that is ordinary text by itself, such as ©
    Picture,
    Hidden,         // it only changes the letters around it
};
Look look(uint32_t letter);
// A drawing of that many pixels each way, as rows of red, green, blue and alpha. Empty if there is none.
std::vector<uint8_t> draw(uint32_t letter, int size);

} // namespace openvchat::emoji
