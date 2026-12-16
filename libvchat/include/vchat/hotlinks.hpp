// OpenVChat libvchat — hotlinks.txt parser and writer (URL links and VCHAT portals).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/binary.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace vchat::hotlinks {

constexpr const char* kWebLink = "URL";
constexpr const char* kPortal = "VCHAT";

struct Hotlink {
    std::string object;
    std::string kind = kWebLink;
    std::string address;
    std::string server;
    std::string channel;
    std::string description;
    bool editable = false;
    bool walk_in = false;
    bool enabled = true;
    double reach = 10000.0;
    std::optional<std::array<double, 6>> destination;

    bool operator==(const Hotlink& o) const;
    bool operator!=(const Hotlink& o) const { return !(*this == o); }
};

Hotlink parse_line(const std::string& line);
std::vector<Hotlink> read(const std::string& text);
std::vector<Hotlink> load(const std::string& path);

std::string format_line(const Hotlink& link);
std::string write(const std::vector<Hotlink>& links);
void save(const std::vector<Hotlink>& links, const std::string& path);

} // namespace vchat::hotlinks
