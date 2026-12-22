// OpenVChat libvchat — letters in V-Chat's files and chat: UTF-8 and the alphabets of Windows in 1998.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <optional>
#include <string>

namespace vchat::letters {

// The original V-Chat keeps and sends one byte a letter, in the alphabet ("code page") of its computer's
// language, and nothing says which. Text of ours is UTF-8. python/vchatfmt/letters.py does the same as this
// file, and tests/letters.txt has examples that both have to get right.

constexpr int kAutomatic = 0;       // tell CP1252 and CP1251 apart by what is written
constexpr int kWestern = 1252;
constexpr int kCyrillic = 1251;

// 874 (Thai) and 1250 (Central European) to 1258 (Vietnamese).
bool known(int code_page);

std::string decode(const std::string& bytes, int code_page);
// Nothing if the text has letters that the code page does not.
std::optional<std::string> encode(const std::string& utf8, int code_page);

// Would these bytes make sense in Russian and its relatives (above 0), or rather in a Western language
// (below 0)? Between them, 0: too little to go by.
int looks_cyrillic(const std::string& bytes);

// The text that somebody's bytes stand for: UTF-8 if they are that, else the code page. When it is up to
// the letters themselves and they do not tell, `rather_cyrillic` decides.
std::string read(const std::string& bytes, int code_page = kAutomatic, bool rather_cyrillic = false);

// For names and texts in files: the first of CP1252, CP1251 and UTF-8 from which read() gets the same text
// back. An original V-Chat of the right language shows the first two properly. Passwords need not be
// read back, only typed again: read_back = false.
std::string write(const std::string& utf8, bool read_back = true);

// Are these bytes this text, in UTF-8 or any old alphabet? For passwords, which nobody should guess at.
bool spells(const std::string& bytes, const std::string& utf8);

// Small letters for capitals, in Latin, Greek and Cyrillic: Windows does not tell Лобби from лобби.
std::string lower(const std::string& utf8);

} // namespace vchat::letters
