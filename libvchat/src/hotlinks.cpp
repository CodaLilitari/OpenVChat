// OpenVChat libvchat — hotlinks.txt parser and writer.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/hotlinks.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace vchat::hotlinks {

namespace {

std::string lstrip_ws(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) {
        ++i;
    }
    return s.substr(i);
}

std::string strip_ws(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string remove_quotes(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch != '"') out.push_back(ch);
    }
    return out;
}

std::pair<std::string, std::string> take_field(const std::string& raw_text, char delimiter) {
    const std::string text = lstrip_ws(raw_text);
    size_t cut = std::string::npos;
    if (!text.empty() && text[0] == '"') {
        const size_t close = text.find('"', 1);
        if (close == std::string::npos) {
            throw FormatError("a quote is never closed");
        }
        cut = (delimiter != '\0') ? text.find(delimiter, close + 1) : text.size();
        if (cut == std::string::npos) {
            throw FormatError("a field is missing");
        }
    } else {
        cut = (delimiter != '\0') ? text.find(delimiter) : text.size();
        if (cut == std::string::npos) {
            throw FormatError("a field is missing");
        }
    }
    std::string value = remove_quotes(strip_ws(text.substr(0, cut)));
    std::string rest = (delimiter != '\0') ? text.substr(cut + 1) : std::string();
    return {std::move(value), std::move(rest)};
}

double parse_double_strict(const std::string& s) {
    if (s.empty()) return 0.0;
    char* end = nullptr;
    const double val = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0') {
        throw FormatError("invalid number: '" + s + "'");
    }
    return val;
}

std::string quote_field(const std::string& value) {
    if (value.find('"') != std::string::npos) {
        throw FormatError("a hotlink field cannot contain a double quote");
    }
    return "\"" + value + "\"";
}

std::string format_number(double value) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.12g", value);
    return std::string(buf);
}

// Match Python str.splitlines() semantics cleanly for CR/LF/CRLF.
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    size_t i = 0;
    while (i < text.size()) {
        const size_t start = i;
        while (i < text.size() && text[i] != '\n' && text[i] != '\r') {
            ++i;
        }
        lines.push_back(text.substr(start, i - start));
        if (i < text.size()) {
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                i += 2;
            } else {
                ++i;
            }
        }
    }
    return lines;
}

} // namespace

bool Hotlink::operator==(const Hotlink& o) const {
    return object == o.object &&
           kind == o.kind &&
           address == o.address &&
           server == o.server &&
           channel == o.channel &&
           description == o.description &&
           editable == o.editable &&
           walk_in == o.walk_in &&
           enabled == o.enabled &&
           reach == o.reach &&
           destination == o.destination;
}

Hotlink parse_line(const std::string& line) {
    std::string rest = line;
    while (!rest.empty() && (rest.back() == '\r' || rest.back() == '\n')) {
        rest.pop_back();
    }
    auto [name, after_name] = take_field(rest, ',');
    auto [kind, after_kind] = take_field(after_name, ',');
    rest = std::move(after_kind);

    Hotlink link;
    link.object = ascii_lower(name);
    link.kind = kind;

    if (kind == kWebLink) {
        auto [addr, after_addr] = take_field(rest, ',');
        auto [desc, unused] = take_field(after_addr, '\0');
        link.address = std::move(addr);
        link.description = std::move(desc);
        return link;
    }
    if (kind != kPortal) {
        throw FormatError("unknown hotlink type '" + kind + "'; V-Chat knows URL and VCHAT");
    }

    auto [srv, r1] = take_field(rest, ',');
    auto [chan, r2] = take_field(r1, ',');
    auto [desc, r3] = take_field(r2, ',');
    auto [ed, r4] = take_field(r3, ',');
    auto [wi, r5] = take_field(r4, ',');
    auto [en, r6] = take_field(r5, ',');

    link.server = std::move(srv);
    link.channel = std::move(chan);
    link.description = std::move(desc);
    link.editable = (ed == "1");
    link.walk_in = (wi == "1");
    link.enabled = (en == "1");

    std::string reach_str;
    try {
        auto [v, r7] = take_field(r6, ',');
        reach_str = std::move(v);
        rest = std::move(r7);
    } catch (const FormatError&) {
        auto [v, r7] = take_field(r6, '\0');
        reach_str = std::move(v);
        rest = std::move(r7);
    }
    link.reach = parse_double_strict(reach_str);

    std::array<double, 6> nums{};
    size_t count = 0;
    for (size_t i = 0; i < 6; ++i) {
        std::string val;
        try {
            auto [v, nxt] = take_field(rest, (i < 5) ? ',' : '\0');
            val = std::move(v);
            rest = std::move(nxt);
        } catch (const FormatError&) {
            break;
        }
        if (val.empty()) {
            break;
        }
        nums[count++] = parse_double_strict(val);
    }
    if (count == 6) {
        link.destination = nums;
    }
    return link;
}

std::vector<Hotlink> read(const std::string& text) {
    std::vector<Hotlink> links;
    const auto lines = split_lines(text);
    for (size_t idx = 0; idx < lines.size(); ++idx) {
        try {
            links.push_back(parse_line(lines[idx]));
        } catch (const FormatError& err) {
            throw FormatError("line " + std::to_string(idx + 1) + ": " + err.what() +
                              ". V-Chat would drop every hotlink in this file.");
        }
    }
    return links;
}

std::vector<Hotlink> load(const std::string& path) {
    const auto bytes = read_file_bytes(path);
    return read(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string format_line(const Hotlink& link) {
    if (link.object.empty()) {
        throw FormatError("a hotlink needs an object name");
    }
    if (link.kind == kWebLink) {
        if (link.address.find(',') != std::string::npos) {
            throw FormatError("a web address cannot contain a comma here; V-Chat would split it");
        }
        return quote_field(link.object) + ",URL," + link.address + "," + quote_field(link.description);
    }
    if (link.kind != kPortal) {
        throw FormatError("unknown hotlink type '" + link.kind + "'");
    }
    if (link.server.empty() || link.server.find(',') != std::string::npos ||
        link.channel.empty() || link.channel.find(',') != std::string::npos) {
        throw FormatError("a portal needs a server and a channel, without commas");
    }
    std::ostringstream oss;
    oss << quote_field(link.object) << ",VCHAT," << link.server << "," << link.channel << ","
        << quote_field(link.description) << ","
        << (link.editable ? "1" : "0") << ","
        << (link.walk_in ? "1" : "0") << ","
        << (link.enabled ? "1" : "0") << ","
        << format_number(link.reach);
    if (link.destination.has_value()) {
        for (double v : *link.destination) {
            oss << "," << format_number(v);
        }
    }
    return oss.str();
}

std::string write(const std::vector<Hotlink>& links) {
    std::string out;
    for (size_t i = 0; i < links.size(); ++i) {
        if (i > 0) out += "\r\n";
        out += format_line(links[i]);
    }
    out += "\r\n";
    return out;
}

void save(const std::vector<Hotlink>& links, const std::string& path) {
    const std::string text = write(links);
    std::vector<uint8_t> bytes(text.begin(), text.end());
    write_file_bytes(path, bytes);
}

} // namespace vchat::hotlinks
