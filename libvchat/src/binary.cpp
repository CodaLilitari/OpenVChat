// OpenVChat libvchat — File I/O and string helpers.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/binary.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace vchat {

std::vector<uint8_t> read_file_bytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw FormatError("cannot open file for reading: " + path);
    }
    const std::streamsize size = in.tellg();
    if (size < 0) {
        throw FormatError("cannot determine size of file: " + path);
    }
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    in.seekg(0, std::ios::beg);
    if (size > 0 && !in.read(reinterpret_cast<char*>(buf.data()), size)) {
        throw FormatError("failed reading file: " + path);
    }
    return buf;
}

void write_file_bytes(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw FormatError("cannot open file for writing: " + path);
    }
    if (!data.empty() && !out.write(reinterpret_cast<const char*>(data.data()),
                                    static_cast<std::streamsize>(data.size()))) {
        throw FormatError("failed writing file: " + path);
    }
}

std::string ascii_lower(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

} // namespace vchat
