// OpenVChat SDL3 Client — emoji: finding them in text, their names and their drawings.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "emoji.hpp"

#include "text.hpp"

#include <SDL3/SDL_stdinc.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

// client/assets/emoji.bin, which tools/build_emoji.py describes; CMake makes a source file of it.
extern const unsigned long long kEmojiFile[];
extern const size_t kEmojiFileSize;

namespace openvchat::emoji {

namespace {

constexpr uint32_t kFirstPacked = 0x34000;      // Unicode has nothing between U+3347A and U+E0000
constexpr uint32_t kVariation = 0xFE0F;         // "as a picture"
constexpr uint32_t kTextStyle = 0xFE0E;         // "as text"
constexpr float kUnits = 36.0f * 32.0f;         // a drawing's width in the steps of the file

bool is_tone(uint32_t letter) { return letter >= 0x1F3FB && letter <= 0x1F3FF; }

class Reader {
public:
    Reader(const uint8_t* at, const uint8_t* end) : at_(at), end_(end) {}

    uint8_t byte() { return at_ < end_ ? *at_++ : uint8_t{0}; }
    uint32_t number() {
        uint32_t n = 0;
        for (int shift = 0; shift < 32; shift += 7) {
            const uint32_t b = byte();
            n |= (b & 127u) << shift;
            if (b < 128u) break;
        }
        return n;
    }
    int step() {
        const uint32_t n = number();
        return static_cast<int>(n >> 1) ^ -static_cast<int>(n & 1u);
    }
    std::string text() {
        const size_t n = std::min<size_t>(number(), static_cast<size_t>(end_ - at_));
        std::string s(reinterpret_cast<const char*>(at_), n);
        at_ += n;
        return s;
    }
    const uint8_t* place() const { return at_; }

private:
    const uint8_t* at_;
    const uint8_t* end_;
};

struct Sequence {
    uint32_t drawing = 0;
    bool plain = false;             // ordinary text by itself
    std::string text;
    int entry = -1;                 // in list(), with skin tones as without them
};

struct Data {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> colours;                   // four bytes each
    std::vector<const uint8_t*> shapes;
    std::vector<const uint8_t*> drawings;
    std::vector<Sequence> sequences;
    std::vector<std::string> groups;
    std::vector<Entry> list;
    std::unordered_map<std::string, size_t> codes;  // name to its place in list
    // Which sequences there are, letter by letter: (node, letter) leads to the next node.
    std::unordered_map<uint64_t, uint32_t> next;
    std::vector<int> ends;                          // the sequence that is complete at a node, or -1

    Data();
    const uint8_t* end() const { return bytes.data() + bytes.size(); }

    struct Match { int sequence = -1; size_t end = 0; };
    // The longest emoji at letters[i]. A sign that is ordinary text by itself counts only if U+FE0F
    // follows, or if `any` is set.
    Match match(const std::u32string& letters, size_t i, bool any = false) const;
};

const Data& data() {
    static const Data d;
    return d;
}

Data::Data() {
    ends.push_back(-1);
    bytes.resize(kEmojiFileSize * 4);                       // it is about twice as large unpacked
    uLongf size = static_cast<uLongf>(bytes.size());
    if (uncompress(bytes.data(), &size, reinterpret_cast<const Bytef*>(kEmojiFile),
                   static_cast<uLong>(kEmojiFileSize)) != Z_OK) return;
    bytes.resize(size);
    bytes.shrink_to_fit();
    Reader in(bytes.data(), end());
    for (const uint8_t expected : {'O', 'V', 'E', 'M', '\1'}) {
        if (in.byte() != expected) return;
    }
    colours.resize(size_t{in.number()} * 4);
    for (auto& c : colours) c = in.byte();
    shapes.resize(in.number());
    for (auto& shape : shapes) {
        shape = in.place();
        while (const int command = in.byte()) {
            for (int n = command < 3 ? 2 : command == 3 ? 4 : 6; n > 0; --n) in.number();
        }
    }
    drawings.resize(in.number());
    for (auto& drawing : drawings) {
        drawing = in.place();
        for (uint32_t n = in.number() * 2; n > 0; --n) in.number();
    }
    sequences.resize(in.number());
    for (size_t i = 0; i < sequences.size(); ++i) {
        auto& s = sequences[i];
        s.drawing = in.number();
        s.plain = in.number() != 0;
        s.text = in.text();
        uint64_t node = 0;
        for (const char32_t letter : text::letters(s.text)) {
            if (letter == kVariation) continue;
            const auto [it, added] = next.emplace(node << 21 | letter, static_cast<uint32_t>(ends.size()));
            if (added) ends.push_back(-1);
            node = it->second;
        }
        if (ends[node] < 0) ends[node] = static_cast<int>(i);
    }
    groups.resize(in.number());
    for (auto& g : groups) g = in.text();
    list.resize(in.number());
    for (size_t i = 0; i < list.size(); ++i) {
        auto& e = list[i];
        e.group = in.number();
        const auto take = [&]() -> std::string {
            const uint32_t n = in.number();
            if (n >= sequences.size()) return {};
            sequences[n].entry = static_cast<int>(i);
            return sequences[n].text;
        };
        e.chars = take();
        for (uint32_t n = in.number(); n > 0; --n) e.tones.push_back(take());
        e.name = in.text();
        e.smiley = in.text();
        const std::string all_codes = in.text();
        for (size_t at = 0; at < all_codes.size();) {
            const size_t end = std::min(all_codes.find(' ', at), all_codes.size());
            e.codes.push_back(all_codes.substr(at, end - at));
            codes.emplace(e.codes.back(), i);
            at = end + 1;
        }
        e.other_names = in.text();
        e.words = in.text();
    }
}

Data::Match Data::match(const std::u32string& t, size_t i, bool any) const {
    Match best;
    uint64_t node = 0;
    for (size_t k = i; k < t.size(); ++k) {
        if (t[k] == kVariation && k > i) continue;
        const auto it = next.find(node << 21 | t[k]);
        if (it == next.end()) break;
        node = it->second;
        if (ends[node] >= 0) best = {ends[node], k + 1};
    }
    if (best.sequence < 0) return best;
    const bool picture = best.end < t.size() && t[best.end] == kVariation;
    if (best.end < t.size() && t[best.end] == kTextStyle) return {};
    if (best.end == i + 1 && sequences[static_cast<size_t>(best.sequence)].plain && !picture && !any) return {};
    if (picture) ++best.end;
    return best;
}

// Every emoji has a letter that takes three bytes or four; most lines have none and are done here.
bool may_have_any(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) >= 0xE2u; });
}

// The text with every emoji replaced by what `put` makes of it.
template <typename Put>
std::string each(const std::string& s, bool any, const Put& put) {
    if (!may_have_any(s)) return s;
    const Data& d = data();
    const std::u32string t = text::letters(s);
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < t.size();) {
        const auto m = d.match(t, i, any);
        if (m.sequence >= 0) {
            put(out, static_cast<size_t>(m.sequence));
            i = m.end;
            continue;
        }
        const bool ours = t[i] >= kFirstPacked && t[i] - kFirstPacked < d.sequences.size();
        text::append_letter(out, ours ? U'\uFFFD' : t[i]);  // nobody else's text has these
        ++i;
    }
    return out;
}

const Entry* entry_of(size_t sequence) {
    const Data& d = data();
    int entry = d.sequences[sequence].entry;
    if (entry < 0) {                                        // two people in different skin tones
        std::u32string bare;
        for (const char32_t letter : text::letters(d.sequences[sequence].text)) {
            if (!is_tone(letter)) bare.push_back(letter);
        }
        const auto m = bare.empty() ? Data::Match{} : d.match(bare, 0, true);
        if (m.sequence >= 0 && m.end == bare.size()) entry = d.sequences[static_cast<size_t>(m.sequence)].entry;
    }
    return entry >= 0 ? &d.list[static_cast<size_t>(entry)] : nullptr;
}

} // namespace

const std::vector<std::string>& groups() { return data().groups; }
const std::vector<Entry>& list() { return data().list; }

std::vector<size_t> search(const std::string& typed) {
    std::string query = typed;
    for (const char* letter : {"ё", "Ё"}) {                 // tools/build_emoji.py has е instead
        for (size_t at; (at = query.find(letter)) != std::string::npos;) query.replace(at, 2, "е");
    }
    std::vector<std::string> wanted;
    for (size_t at = 0; at < query.size();) {
        const size_t end = std::min(query.find_first_of(" \t:_", at), query.size());
        if (end > at) wanted.push_back(query.substr(at, end - at));
        at = end + 1;
    }
    const auto starts_a_word = [](const std::string& in, const std::string& w) {
        for (const char* at = SDL_strcasestr(in.c_str(), w.c_str()); at; at = SDL_strcasestr(at + 1, w.c_str())) {
            if (at == in.c_str() || std::char_traits<char>::find(" _-(|", 5, at[-1])) return true;
        }
        return false;
    };
    std::vector<std::pair<int, size_t>> found;
    const auto& all = list();
    for (size_t i = 0; i < all.size() && !wanted.empty(); ++i) {
        const Entry& e = all[i];
        const std::string others = "|" + e.other_names + "|";
        int score = SDL_strcasecmp(e.name.c_str(), query.c_str()) == 0 ||
                    SDL_strcasestr(others.c_str(), ("|" + query + "|").c_str()) ? 1 : 0;
        for (const auto& w : wanted) {
            const bool in_name = starts_a_word(e.name, w) || starts_a_word(e.other_names, w);
            const bool in_codes = std::any_of(e.codes.begin(), e.codes.end(),
                                              [&](const std::string& c) { return starts_a_word(c, w); });
            if (!in_name && !in_codes && !starts_a_word(e.words, w)) {
                score = -1;
                break;
            }
            score += in_name ? 2 : in_codes ? 1 : 0;
        }
        if (score >= 0) found.emplace_back(-score, i);
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<size_t> out;
    for (const auto& f : found) out.push_back(f.second);
    return out;
}

std::string packed(const std::string& s) {
    return each(s, false, [](std::string& out, size_t sequence) {
        text::append_letter(out, static_cast<char32_t>(kFirstPacked + sequence));
    });
}

std::string unpacked(const std::string& s) {
    if (!may_have_any(s)) return s;
    const Data& d = data();
    std::string out;
    for (const char32_t letter : text::letters(s)) {
        if (letter >= kFirstPacked && letter - kFirstPacked < d.sequences.size()) {
            out += d.sequences[letter - kFirstPacked].text;
        } else {
            text::append_letter(out, letter);
        }
    }
    return out;
}

std::string with_codes_replaced(const std::string& s) {
    std::string out;
    size_t from = 0;
    for (size_t open = s.find(':'); open != std::string::npos;) {
        const size_t close = s.find(':', open + 1);
        if (close == std::string::npos) break;
        const auto it = data().codes.find(s.substr(open + 1, close - open - 1));
        if (it == data().codes.end()) {
            open = close;                                   // it may open the next one
            continue;
        }
        out += s.substr(from, open - from) + data().list[it->second].chars;
        from = close + 1;
        open = s.find(':', from);
    }
    return out + s.substr(from);
}

std::string spoken(const std::string& s) {
    std::string last;
    return each(s, true, [&](std::string& out, size_t sequence) {
        const Entry* e = entry_of(sequence);
        if (!e) return;
        if (e->name == last && !out.empty() && out.back() == ' ') return;   // once is enough of 🖤🖤🖤
        last = e->name;
        if (!out.empty() && out.back() != ' ') out += ' ';
        out += e->name + ' ';
    });
}

std::string as_smileys(const std::string& s) {
    return each(s, false, [](std::string& out, size_t sequence) {
        const Entry* e = entry_of(sequence);
        if (!e) return;
        if (!e->smiley.empty()) out += e->smiley;
        else if (!e->codes.empty()) out += ":" + e->codes.front() + ":";
        else out += "(" + e->name + ")";
    });
}

Look look(uint32_t letter) {
    if (letter < 0xA9u) return Look::None;
    if (letter == 0xADu || (letter >= 0x200Bu && letter <= 0x200Fu) || (letter >= 0x202Au && letter <= 0x202Eu) ||
        (letter >= 0x2060u && letter <= 0x206Fu) || letter == 0x20E3u || (letter >= 0xFE00u && letter <= 0xFE0Fu) ||
        letter == 0xFEFFu || (letter >= 0xE0000u && letter <= 0xE01EFu)) return Look::Hidden;
    const Data& d = data();
    if (letter >= kFirstPacked && letter - kFirstPacked < d.sequences.size()) return Look::Picture;
    const auto it = d.next.find(letter);
    if (it == d.next.end() || d.ends[it->second] < 0) return Look::None;
    return d.sequences[static_cast<size_t>(d.ends[it->second])].plain ? Look::Text : Look::Picture;
}

std::vector<uint8_t> draw(uint32_t letter, int size) {
    const Data& d = data();
    size_t sequence = d.sequences.size();
    if (letter >= kFirstPacked) {
        sequence = letter - kFirstPacked;
    } else if (const auto it = d.next.find(letter); it != d.next.end() && d.ends[it->second] >= 0) {
        sequence = static_cast<size_t>(d.ends[it->second]);
    }
    if (sequence >= d.sequences.size() || size < 1 || size > 512) return {};

    // Drawn several times as large, without soft edges, and shrunk at the end: layers that share an edge
    // then leave no line between them.
    const int fine = size <= 24 ? 6 : size <= 96 ? 4 : 3;
    const int side = size * fine;
    const float scale = static_cast<float>(side) / kUnits;
    std::vector<float> big(static_cast<size_t>(side) * static_cast<size_t>(side) * 4u);

    struct Crossing { int row; float x; int way; };
    std::vector<Crossing> crossings;
    const auto edge = [&](float x0, float y0, float x1, float y1) {
        const int way = y0 < y1 ? 1 : -1;
        if (way < 0) {
            std::swap(x0, x1);
            std::swap(y0, y1);
        }
        const int first = std::max(0, static_cast<int>(std::ceil(y0 - 0.5f)));
        const int last = std::min(side, static_cast<int>(std::ceil(y1 - 0.5f)));
        for (int row = first; row < last; ++row) {
            const float along = (static_cast<float>(row) + 0.5f - y0) / (y1 - y0);
            crossings.push_back({row, x0 + (x1 - x0) * along, way});
        }
    };

    const uint32_t drawing = d.sequences[sequence].drawing;
    if (drawing >= d.drawings.size()) return {};
    Reader layers(d.drawings[drawing], d.end());
    for (uint32_t left = layers.number(); left > 0; --left) {
        const uint32_t shape = layers.number();
        const size_t colour = size_t{layers.number()} * 4;
        if (shape >= d.shapes.size() || colour + 4 > d.colours.size()) return {};

        crossings.clear();
        Reader in(d.shapes[shape], d.end());
        int px = 0, py = 0;                                 // where the pen is, in the file's steps
        float x = 0, y = 0, start_x = 0, start_y = 0;       // the same in pixels
        const auto point = [&](float& to_x, float& to_y) {
            px += in.step();
            py += in.step();
            to_x = static_cast<float>(px) * scale;
            to_y = static_cast<float>(py) * scale;
        };
        while (const int command = in.byte()) {
            float ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
            if (command == 1) {
                edge(x, y, start_x, start_y);
                point(x, y);
                start_x = x;
                start_y = y;
            } else if (command == 2) {
                point(cx, cy);
                edge(x, y, cx, cy);
                x = cx;
                y = cy;
            } else {
                point(ax, ay);
                if (command == 3) {                         // a quadratic curve is a cubic one too
                    point(cx, cy);
                    bx = cx + (ax - cx) * 2.0f / 3.0f;
                    by = cy + (ay - cy) * 2.0f / 3.0f;
                    ax = x + (ax - x) * 2.0f / 3.0f;
                    ay = y + (ay - y) * 2.0f / 3.0f;
                } else {
                    point(bx, by);
                    point(cx, cy);
                }
                const float bend = std::fabs(ax - x) + std::fabs(ay - y) + std::fabs(bx - ax) +
                                   std::fabs(by - ay) + std::fabs(cx - bx) + std::fabs(cy - by);
                const int parts = std::clamp(static_cast<int>(std::sqrt(bend) * 1.5f), 1, 64);
                float from_x = x, from_y = y;
                for (int i = 1; i <= parts; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(parts), u = 1.0f - t;
                    const float k0 = u * u * u, k1 = 3.0f * u * u * t, k2 = 3.0f * u * t * t, k3 = t * t * t;
                    const float to_x = k0 * x + k1 * ax + k2 * bx + k3 * cx;
                    const float to_y = k0 * y + k1 * ay + k2 * by + k3 * cy;
                    edge(from_x, from_y, to_x, to_y);
                    from_x = to_x;
                    from_y = to_y;
                }
                x = cx;
                y = cy;
            }
        }
        edge(x, y, start_x, start_y);

        std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) {
            return a.row != b.row ? a.row < b.row : a.x < b.x;
        });
        const float alpha = static_cast<float>(d.colours[colour + 3]) / 255.0f;
        const float ink[3] = {static_cast<float>(d.colours[colour]) * alpha,
                              static_cast<float>(d.colours[colour + 1]) * alpha,
                              static_cast<float>(d.colours[colour + 2]) * alpha};
        int winding = 0;                                    // inside, unless the outlines so far cancel out
        for (size_t i = 0; i < crossings.size(); ++i) {
            const int row = crossings[i].row;
            winding += crossings[i].way;
            if (i + 1 == crossings.size() || crossings[i + 1].row != row) {
                winding = 0;
                continue;
            }
            if (winding == 0) continue;
            const int from = std::max(0, static_cast<int>(std::ceil(crossings[i].x - 0.5f)));
            const int to = std::min(side, static_cast<int>(std::ceil(crossings[i + 1].x - 0.5f)));
            float* pixel = big.data() + static_cast<size_t>(row * side + from) * 4u;
            for (int column = from; column < to; ++column, pixel += 4) {
                for (int c = 0; c < 3; ++c) pixel[c] = pixel[c] * (1.0f - alpha) + ink[c];
                pixel[3] = pixel[3] * (1.0f - alpha) + alpha;
            }
        }
    }

    std::vector<uint8_t> out(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
    for (int row = 0; row < size; ++row) {
        for (int column = 0; column < size; ++column) {
            float sum[4] = {};
            for (int i = 0; i < fine * fine; ++i) {
                const size_t at = static_cast<size_t>((row * fine + i / fine) * side + column * fine + i % fine) * 4u;
                for (size_t c = 0; c < 4; ++c) sum[c] += big[at + c];
            }
            uint8_t* pixel = out.data() + static_cast<size_t>(row * size + column) * 4u;
            if (sum[3] <= 0.0f) continue;
            for (int c = 0; c < 3; ++c) pixel[c] = static_cast<uint8_t>(std::min(255.0f, sum[c] / sum[3] + 0.5f));
            pixel[3] = static_cast<uint8_t>(sum[3] / static_cast<float>(fine * fine) * 255.0f + 0.5f);
        }
    }
    return out;
}

} // namespace openvchat::emoji
