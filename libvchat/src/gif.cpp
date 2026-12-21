// OpenVChat libvchat — GIF87a/GIF89a reader and writer.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/gif.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace vchat::gif {

namespace {

uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

void write_le16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

std::vector<uint8_t> read_sub_blocks(const uint8_t* data, size_t size, size_t& pos) {
    std::vector<uint8_t> out;
    while (pos < size) {
        const uint8_t n = data[pos++];
        if (n == 0) {
            return out;
        }
        const size_t take = std::min(static_cast<size_t>(n), size - pos);
        out.insert(out.end(), data + pos, data + pos + take);
        pos += take;
    }
    return out;
}

std::vector<uint8_t> lzw_decode(const std::vector<uint8_t>& data, int min_size, size_t count) {
    const int clear = 1 << min_size;
    const int end = clear + 1;
    int code_size = min_size + 1;
    int next_code = end + 1;

    // Prefix + suffix table for O(1) dictionary insertion without copying strings.
    std::vector<int> prefix(4096, -1);
    std::vector<uint8_t> suffix(4096, 0);
    std::vector<uint8_t> first_byte(4096, 0);
    for (int i = 0; i < clear; ++i) {
        suffix[i] = static_cast<uint8_t>(i);
        first_byte[i] = static_cast<uint8_t>(i);
    }

    std::vector<uint8_t> out;
    out.reserve(count);
    std::vector<uint8_t> stack;
    stack.reserve(4096);

    int prev = -1;
    uint32_t bits = 0;
    int nbits = 0;
    size_t pos = 0;

    auto emit_code = [&](int code) {
        stack.clear();
        int cur = code;
        while (cur >= 0) {
            stack.push_back(suffix[cur]);
            cur = prefix[cur];
        }
        for (auto it = stack.rbegin(); it != stack.rend() && out.size() < count; ++it) {
            out.push_back(*it);
        }
    };

    while (out.size() < count) {
        while (nbits < code_size) {
            if (pos >= data.size()) {
                return out;
            }
            bits |= static_cast<uint32_t>(data[pos++]) << nbits;
            nbits += 8;
        }
        const int code = static_cast<int>(bits & ((1u << code_size) - 1u));
        bits >>= code_size;
        nbits -= code_size;

        if (code == clear) {
            code_size = min_size + 1;
            next_code = end + 1;
            prev = -1;
            continue;
        }
        if (code == end) {
            break;
        }
        if (prev < 0) {
            if (code >= next_code) {
                break;
            }
            emit_code(code);
            prev = code;
            continue;
        }
        uint8_t added_byte = 0;
        if (code < next_code) {
            emit_code(code);
            added_byte = first_byte[code];
        } else if (code == next_code) {
            added_byte = first_byte[prev];
            if (next_code < 4096) {
                prefix[next_code] = prev;
                suffix[next_code] = added_byte;
                first_byte[next_code] = first_byte[prev];
                emit_code(next_code);
            } else {
                emit_code(prev);
                if (out.size() < count) {
                    out.push_back(added_byte);
                }
            }
        } else {
            break;
        }

        if (next_code < 4096) {
            prefix[next_code] = prev;
            suffix[next_code] = added_byte;
            first_byte[next_code] = first_byte[prev];
            next_code++;
            if (next_code == (1 << code_size) && code_size < 12) {
                code_size++;
            }
        }
        prev = code;
    }
    if (out.size() > count) {
        out.resize(count);
    }
    return out;
}

std::vector<uint8_t> lzw_encode(const std::vector<uint8_t>& pixels, int min_size) {
    const int clear = 1 << min_size;
    const int end = clear + 1;

    std::vector<uint8_t> out;
    uint32_t bits = 0;
    int nbits = 0;

    auto emit = [&](int code, int size) {
        bits |= static_cast<uint32_t>(code) << nbits;
        nbits += size;
        while (nbits >= 8) {
            out.push_back(static_cast<uint8_t>(bits & 0xFFu));
            bits >>= 8;
            nbits -= 8;
        }
    };

    int code_size = min_size + 1;
    int next_code = end + 1;
    std::unordered_map<uint32_t, int> table;
    table.reserve(4096);

    emit(clear, code_size);
    int prefix = -1;
    for (uint8_t c : pixels) {
        if (prefix < 0) {
            prefix = c;
            continue;
        }
        const uint32_t key = (static_cast<uint32_t>(prefix) << 8) | c;
        auto it = table.find(key);
        if (it != table.end()) {
            prefix = it->second;
            continue;
        }
        emit(prefix, code_size);
        table[key] = next_code;
        if (next_code == (1 << code_size) && code_size < 12) {
            code_size++;
        }
        next_code++;
        if (next_code == 4096) {
            emit(clear, code_size);
            code_size = min_size + 1;
            next_code = end + 1;
            table.clear();
        }
        prefix = c;
    }
    if (prefix >= 0) {
        emit(prefix, code_size);
    }
    emit(end, code_size);
    if (nbits > 0) {
        out.push_back(static_cast<uint8_t>(bits & 0xFFu));
    }
    return out;
}

} // namespace

std::vector<uint8_t> GifImage::to_rgba_vchat() const {
    if (transparent.has_value()) {
        return image.to_rgba(transparent, std::nullopt);
    }
    return image.to_rgba(std::nullopt, png8::RGB{0, 255, 0});
}

GifImage read(const uint8_t* data, size_t size) {
    if (size < 13 || (std::memcmp(data, "GIF87a", 6) != 0 && std::memcmp(data, "GIF89a", 6) != 0)) {
        throw FormatError("not a GIF file");
    }
    const uint16_t width = read_le16(data + 6);
    const uint16_t height = read_le16(data + 8);
    const uint8_t packed = data[10];
    const uint8_t background = data[11];
    size_t pos = 13;
    check_picture_size(width, height);

    std::vector<png8::RGB> global_pal;
    if (packed & 0x80u) {
        const size_t n = size_t(2) << (packed & 7u);
        if (pos + 3 * n > size) {
            throw FormatError("truncated GIF global palette");
        }
        global_pal.resize(n);
        for (size_t i = 0; i < n; ++i) {
            global_pal[i] = png8::RGB{data[pos + 3 * i], data[pos + 3 * i + 1], data[pos + 3 * i + 2]};
        }
        pos += 3 * n;
    }

    std::optional<uint8_t> transparent;
    while (pos < size) {
        const uint8_t kind = data[pos++];
        if (kind == 0x21u) {
            if (pos >= size) break;
            const uint8_t label = data[pos++];
            const auto body = read_sub_blocks(data, size, pos);
            if (label == 0xF9u && body.size() >= 4 && (body[0] & 1u)) {
                transparent = body[3];
            }
        } else if (kind == 0x2Cu) {
            if (pos + 9 > size) {
                throw FormatError("truncated GIF image descriptor");
            }
            const uint16_t left = read_le16(data + pos + 0);
            const uint16_t top = read_le16(data + pos + 2);
            const uint16_t w = read_le16(data + pos + 4);
            const uint16_t h = read_le16(data + pos + 6);
            const uint8_t flags = data[pos + 8];
            pos += 9;
            check_picture_size(w, h);

            std::vector<png8::RGB> local_pal = global_pal;
            if (flags & 0x80u) {
                const size_t n = size_t(2) << (flags & 7u);
                if (pos + 3 * n > size) {
                    throw FormatError("truncated GIF local palette");
                }
                local_pal.resize(n);
                for (size_t i = 0; i < n; ++i) {
                    local_pal[i] = png8::RGB{data[pos + 3 * i], data[pos + 3 * i + 1], data[pos + 3 * i + 2]};
                }
                pos += 3 * n;
            }
            if (pos >= size) {
                throw FormatError("truncated GIF LZW minimum code size");
            }
            const int min_size = data[pos++];
            if (min_size < 2 || min_size > 11) {
                throw FormatError("the GIF's code size is out of range");
            }
            const auto stream = read_sub_blocks(data, size, pos);
            const size_t expected = static_cast<size_t>(w) * h;
            auto pixels = lzw_decode(stream, min_size, expected);
            if (pixels.size() < expected) {
                pixels.resize(expected, 0);
            }
            if ((flags & 0x40u) && expected > 0) {
                std::vector<uint8_t> ordered(expected, 0);
                static constexpr int kStarts[4] = {0, 4, 2, 1};
                static constexpr int kSteps[4] = {8, 8, 4, 2};
                size_t src_row = 0;
                for (int pass = 0; pass < 4; ++pass) {
                    for (int y = kStarts[pass]; y < h; y += kSteps[pass]) {
                        std::memcpy(ordered.data() + static_cast<size_t>(y) * w,
                                    pixels.data() + src_row * w, w);
                        src_row++;
                    }
                }
                pixels.swap(ordered);
            }

            const uint8_t bg = (background < std::max<size_t>(local_pal.size(), 1)) ? background : 0;
            std::vector<uint8_t> canvas(static_cast<size_t>(width) * height, bg);
            for (uint16_t y = 0; y < h && w > 0; ++y) {
                if (static_cast<uint32_t>(top) + y < height && left < width) {
                    const size_t copy_w = std::min<size_t>(w, width - left);
                    std::memcpy(canvas.data() + static_cast<size_t>(top + y) * width + left,
                                pixels.data() + static_cast<size_t>(y) * w, copy_w);
                }
            }

            GifImage result;
            result.image.width = width;
            result.image.height = height;
            result.image.pixels = std::move(canvas);
            result.image.palette = std::move(local_pal);
            result.transparent = transparent;
            return result;
        } else if (kind == 0x3Bu) {
            break;
        }
    }
    throw FormatError("the GIF has no image");
}

GifImage read(const std::vector<uint8_t>& data) {
    return read(data.data(), data.size());
}

GifImage load(const std::string& path) {
    return read(read_file_bytes(path));
}

std::vector<uint8_t> write(const png8::IndexedImage& image) {
    if (image.pixels.size() != static_cast<size_t>(image.width) * image.height) {
        throw FormatError("the pixel count does not match the image size");
    }
    if (image.palette.empty() || image.palette.size() > 256) {
        throw FormatError("a GIF needs 1 to 256 palette entries");
    }
    if (image.width > 0xFFFFu || image.height > 0xFFFFu) {
        throw FormatError("GIF dimensions exceed 65535");
    }
    for (uint8_t px : image.pixels) {
        if (px >= image.palette.size()) {
            throw FormatError("a pixel uses a palette entry that does not exist");
        }
    }

    int bits = 1;
    while ((static_cast<size_t>(1) << bits) < image.palette.size()) {
        bits++;
    }
    const size_t table_size = static_cast<size_t>(1) << bits;

    std::vector<uint8_t> out;
    const char hdr[6] = {'G', 'I', 'F', '8', '9', 'a'};
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(hdr),
               reinterpret_cast<const uint8_t*>(hdr) + 6);
    write_le16(out, static_cast<uint16_t>(image.width));
    write_le16(out, static_cast<uint16_t>(image.height));
    out.push_back(static_cast<uint8_t>(0x80u | ((bits - 1) << 4) | (bits - 1)));
    out.push_back(0);
    out.push_back(0);

    for (size_t i = 0; i < table_size; ++i) {
        const png8::RGB c = (i < image.palette.size()) ? image.palette[i] : png8::RGB{0, 0, 0};
        out.push_back(c.r);
        out.push_back(c.g);
        out.push_back(c.b);
    }

    out.push_back(0x2Cu);
    write_le16(out, 0);
    write_le16(out, 0);
    write_le16(out, static_cast<uint16_t>(image.width));
    write_le16(out, static_cast<uint16_t>(image.height));
    out.push_back(0);

    const int min_size = std::max(2, bits);
    const auto data = lzw_encode(image.pixels, min_size);
    out.push_back(static_cast<uint8_t>(min_size));
    for (size_t i = 0; i < data.size(); i += 255) {
        const size_t chunk = std::min<size_t>(255, data.size() - i);
        out.push_back(static_cast<uint8_t>(chunk));
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(i),
                   data.begin() + static_cast<std::ptrdiff_t>(i + chunk));
    }
    out.push_back(0x00u);
    out.push_back(0x3Bu);
    return out;
}

void save(const png8::IndexedImage& image, const std::string& path) {
    write_file_bytes(path, vchat::gif::write(image));
}

} // namespace vchat::gif
