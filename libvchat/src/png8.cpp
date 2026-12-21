// OpenVChat libvchat — PNG reader/writer (8-bit indexed + 32-bit RGBA decoder for HD packs).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/png8.hpp"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vchat::png8 {

namespace {

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void write_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
    return static_cast<uint8_t>((pb <= pc) ? b : c);
}

// Inflates at most `limit` bytes: a small file must not be able to fill the memory.
std::vector<uint8_t> zlib_decompress_up_to(const uint8_t* src, size_t src_len, size_t limit) {
    z_stream strm{};
    if (inflateInit(&strm) != Z_OK) {
        throw FormatError("zlib inflateInit failed");
    }
    strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    strm.avail_in = static_cast<uInt>(src_len);

    std::vector<uint8_t> out;
    uint8_t chunk[32768];
    int ret = Z_OK;
    while (ret == Z_OK && out.size() < limit) {
        const size_t room = std::min(sizeof(chunk), limit - out.size());
        strm.next_out = chunk;
        strm.avail_out = static_cast<uInt>(room);
        ret = inflate(&strm, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&strm);
            throw FormatError("zlib inflate failed (" + std::to_string(ret) + ")");
        }
        const size_t have = room - strm.avail_out;
        out.insert(out.end(), chunk, chunk + have);
    }
    inflateEnd(&strm);
    return out;
}

std::vector<uint8_t> zlib_compress_level9(const uint8_t* src, size_t src_len) {
    uLongf bound = compressBound(static_cast<uLong>(src_len));
    std::vector<uint8_t> out(bound);
    const int ret = compress2(out.data(), &bound, src, static_cast<uLong>(src_len), 9);
    if (ret != Z_OK) {
        throw FormatError("zlib compress2 failed (" + std::to_string(ret) + ")");
    }
    out.resize(bound);
    return out;
}

struct ParsedChunks {
    uint32_t width = 0;
    uint32_t height = 0;
    uint8_t depth = 0;
    uint8_t colour_type = 0;
    uint8_t compression = 0;
    uint8_t filter = 0;
    uint8_t interlace = 0;
    bool has_ihdr = false;
    std::vector<RGB> palette;
    std::optional<std::vector<uint8_t>> trns;
    std::vector<uint8_t> idat;
    std::vector<std::string> chunk_names;
};

ParsedChunks parse_png_chunks(const uint8_t* data, size_t size) {
    if (!has_signature(data, size)) {
        throw FormatError("not a PNG file");
    }
    ParsedChunks parsed;
    size_t pos = 8;
    bool saw_iend = false;
    while (size - pos >= 12) {   // length, kind and checksum; less than that cannot be a chunk
        const uint32_t length = read_be32(data + pos);
        const char* kind_ptr = reinterpret_cast<const char*>(data + pos + 4);
        std::string kind(kind_ptr, 4);
        if (static_cast<size_t>(length) > size - pos - 12) {
            throw FormatError("the " + kind + " chunk is cut short");
        }
        const uint8_t* body = data + pos + 8;
        const uint32_t expected_crc = read_be32(data + pos + 8 + length);
        uLong crc = crc32(0L, Z_NULL, 0);
        crc = crc32(crc, data + pos + 4, 4);
        if (length > 0) {
            crc = crc32(crc, body, length);
        }
        if (static_cast<uint32_t>(crc) != expected_crc) {
            throw FormatError("the " + kind + " chunk has a bad checksum");
        }

        parsed.chunk_names.push_back(kind);
        if (kind == "IHDR") {
            if (length != 13) {
                throw FormatError("invalid IHDR length");
            }
            parsed.width = read_be32(body);
            parsed.height = read_be32(body + 4);
            parsed.depth = body[8];
            parsed.colour_type = body[9];
            parsed.compression = body[10];
            parsed.filter = body[11];
            parsed.interlace = body[12];
            parsed.has_ihdr = true;
        } else if (kind == "PLTE") {
            if (length % 3 != 0) {
                throw FormatError("the palette's length is not a multiple of 3");
            }
            parsed.palette.resize(length / 3);
            for (size_t i = 0; i < parsed.palette.size(); ++i) {
                parsed.palette[i] = RGB{body[3 * i], body[3 * i + 1], body[3 * i + 2]};
            }
        } else if (kind == "tRNS") {
            parsed.trns = std::vector<uint8_t>(body, body + length);
        } else if (kind == "IDAT") {
            parsed.idat.insert(parsed.idat.end(), body, body + length);
        } else if (kind == "IEND") {
            saw_iend = true;
            break;
        }
        pos += 12 + length;
    }
    if (!saw_iend) {
        throw FormatError("the PNG has no IEND chunk");
    }
    if (!parsed.has_ihdr) {
        throw FormatError("the PNG has no IHDR chunk");
    }
    check_picture_size(parsed.width, parsed.height);
    return parsed;
}

std::vector<uint8_t> unfilter_scanlines(const std::vector<uint8_t>& raw,
                                        uint32_t width, uint32_t height, size_t bpp) {
    const size_t row_bytes = static_cast<size_t>(width) * bpp;
    const size_t stride = row_bytes + 1;
    if (raw.size() < stride * static_cast<size_t>(height)) {
        throw FormatError("the image data is cut short");
    }
    std::vector<uint8_t> pixels(row_bytes * static_cast<size_t>(height));
    std::vector<uint8_t> prev(row_bytes, 0);
    std::vector<uint8_t> line(row_bytes, 0);

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t filter_type = raw[y * stride];
        const uint8_t* src = raw.data() + y * stride + 1;
        switch (filter_type) {
            case 0:
                std::memcpy(line.data(), src, row_bytes);
                break;
            case 1:
                for (size_t x = 0; x < row_bytes; ++x) {
                    const uint8_t a = (x >= bpp) ? line[x - bpp] : 0;
                    line[x] = static_cast<uint8_t>((src[x] + a) & 0xFFu);
                }
                break;
            case 2:
                for (size_t x = 0; x < row_bytes; ++x) {
                    line[x] = static_cast<uint8_t>((src[x] + prev[x]) & 0xFFu);
                }
                break;
            case 3:
                for (size_t x = 0; x < row_bytes; ++x) {
                    const int a = (x >= bpp) ? line[x - bpp] : 0;
                    const int b = prev[x];
                    line[x] = static_cast<uint8_t>((src[x] + ((a + b) >> 1)) & 0xFFu);
                }
                break;
            case 4:
                for (size_t x = 0; x < row_bytes; ++x) {
                    const int a = (x >= bpp) ? line[x - bpp] : 0;
                    const int b = prev[x];
                    const int c = (x >= bpp) ? prev[x - bpp] : 0;
                    line[x] = static_cast<uint8_t>((src[x] + paeth(a, b, c)) & 0xFFu);
                }
                break;
            default:
                throw FormatError("unknown PNG filter type " + std::to_string(filter_type));
        }
        std::memcpy(pixels.data() + static_cast<size_t>(y) * row_bytes, line.data(), row_bytes);
        prev.swap(line);
    }
    return pixels;
}

void append_chunk(std::vector<uint8_t>& out, const char kind[4],
                  const uint8_t* body, size_t body_len) {
    write_be32(out, static_cast<uint32_t>(body_len));
    const size_t kind_pos = out.size();
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(kind),
               reinterpret_cast<const uint8_t*>(kind) + 4);
    if (body_len > 0) {
        out.insert(out.end(), body, body + body_len);
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data() + kind_pos, static_cast<uInt>(4 + body_len));
    write_be32(out, static_cast<uint32_t>(crc));
}

} // namespace

IndexedImage IndexedImage::crop(uint32_t x, uint32_t y, uint32_t w, uint32_t h) const {
    if (x + w > width || y + h > height) {
        throw FormatError("crop rectangle out of bounds");
    }
    IndexedImage out;
    out.width = w;
    out.height = h;
    out.palette = palette;
    out.alpha = alpha;
    out.pixels.resize(static_cast<size_t>(w) * h);
    for (uint32_t yy = 0; yy < h; ++yy) {
        const size_t src_off = static_cast<size_t>(y + yy) * width + x;
        const size_t dst_off = static_cast<size_t>(yy) * w;
        std::memcpy(out.pixels.data() + dst_off, pixels.data() + src_off, w);
    }
    return out;
}

std::vector<uint8_t> IndexedImage::index_of(RGB rgb) const {
    std::vector<uint8_t> found;
    for (size_t i = 0; i < palette.size() && i < 256; ++i) {
        if (palette[i] == rgb) {
            found.push_back(static_cast<uint8_t>(i));
        }
    }
    return found;
}

std::vector<uint8_t> IndexedImage::to_rgba(std::optional<uint8_t> transparent_index,
                                           std::optional<RGB> colour_key) const {
    const size_t count = static_cast<size_t>(width) * height;
    std::vector<uint8_t> out(count * 4, 0);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t idx = pixels[i];
        RGB c{0, 0, 0};
        if (idx < palette.size()) {
            c = palette[idx];
        }
        uint8_t a = 255;
        if (transparent_index.has_value() && idx == *transparent_index) {
            a = 0;
        } else if (colour_key.has_value() && c == *colour_key) {
            a = 0;
        } else if (alpha.has_value() && idx < alpha->size()) {
            a = (*alpha)[idx];
        }
        out[4 * i + 0] = c.r;
        out[4 * i + 1] = c.g;
        out[4 * i + 2] = c.b;
        out[4 * i + 3] = a;
    }
    return out;
}

bool has_signature(const uint8_t* data, size_t size) {
    return size >= 8 && std::memcmp(data, kSignature, 8) == 0;
}

IndexedImage read(const uint8_t* data, size_t size) {
    ParsedChunks parsed = parse_png_chunks(data, size);
    if (parsed.colour_type != 3 || parsed.depth != 8) {
        throw FormatError("not an 8-bit palette image (bit depth " +
                          std::to_string(parsed.depth) + ", colour type " +
                          std::to_string(parsed.colour_type) + ")");
    }
    if (parsed.interlace != 0) {
        throw FormatError("interlaced PNGs are not supported");
    }
    const std::vector<uint8_t> raw = zlib_decompress_up_to(
        parsed.idat.data(), parsed.idat.size(),
        (static_cast<size_t>(parsed.width) + 1) * parsed.height);
    IndexedImage img;
    img.width = parsed.width;
    img.height = parsed.height;
    img.pixels = unfilter_scanlines(raw, parsed.width, parsed.height, 1);
    img.palette = std::move(parsed.palette);
    img.alpha = std::move(parsed.trns);
    img.chunks = std::move(parsed.chunk_names);
    return img;
}

IndexedImage read(const std::vector<uint8_t>& data) {
    return read(data.data(), data.size());
}

IndexedImage load(const std::string& path) {
    return read(read_file_bytes(path));
}

std::vector<uint8_t> write(const IndexedImage& image, std::optional<int> dpi) {
    if (image.pixels.size() != static_cast<size_t>(image.width) * image.height) {
        throw FormatError("the pixel count does not match the image size");
    }
    if (image.palette.empty() || image.palette.size() > 256) {
        throw FormatError("a palette image needs 1 to 256 palette entries");
    }
    for (uint8_t px : image.pixels) {
        if (px >= image.palette.size()) {
            throw FormatError("a pixel uses a palette entry that does not exist");
        }
    }

    std::vector<uint8_t> out(kSignature, kSignature + 8);

    std::vector<uint8_t> ihdr;
    write_be32(ihdr, image.width);
    write_be32(ihdr, image.height);
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(3);  // colour type: indexed
    ihdr.push_back(0);  // compression
    ihdr.push_back(0);  // filter
    ihdr.push_back(0);  // interlace
    append_chunk(out, "IHDR", ihdr.data(), ihdr.size());

    std::vector<uint8_t> plte;
    plte.reserve(image.palette.size() * 3);
    for (const auto& c : image.palette) {
        plte.push_back(c.r);
        plte.push_back(c.g);
        plte.push_back(c.b);
    }
    append_chunk(out, "PLTE", plte.data(), plte.size());

    if (image.alpha.has_value() && !image.alpha->empty()) {
        append_chunk(out, "tRNS", image.alpha->data(), image.alpha->size());
    }
    if (dpi.has_value() && *dpi > 0) {
        const uint32_t per_metre = static_cast<uint32_t>(std::llround(*dpi / 0.0254));
        std::vector<uint8_t> phys;
        write_be32(phys, per_metre);
        write_be32(phys, per_metre);
        phys.push_back(1);
        append_chunk(out, "pHYs", phys.data(), phys.size());
    }

    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(image.height) * (static_cast<size_t>(image.width) + 1));
    for (uint32_t y = 0; y < image.height; ++y) {
        raw.push_back(0);
        const uint8_t* row = image.pixels.data() + static_cast<size_t>(y) * image.width;
        raw.insert(raw.end(), row, row + image.width);
    }
    const std::vector<uint8_t> compressed = zlib_compress_level9(raw.data(), raw.size());
    append_chunk(out, "IDAT", compressed.data(), compressed.size());
    append_chunk(out, "IEND", nullptr, 0);
    return out;
}

void save(const IndexedImage& image, const std::string& path, std::optional<int> dpi) {
    write_file_bytes(path, write(image, dpi));
}

RgbaImage read_rgba(const uint8_t* data, size_t size) {
    ParsedChunks parsed = parse_png_chunks(data, size);
    if (parsed.depth != 8 || parsed.interlace != 0) {
        throw FormatError("unsupported PNG format for RGBA loader (requires 8-bit non-interlaced)");
    }
    size_t bpp = 0;
    switch (parsed.colour_type) {
        case 0: bpp = 1; break;  // grayscale
        case 2: bpp = 3; break;  // RGB
        case 3: bpp = 1; break;  // indexed
        case 4: bpp = 2; break;  // gray+alpha
        case 6: bpp = 4; break;  // RGBA
        default: throw FormatError("unsupported PNG colour type");
    }
    const std::vector<uint8_t> raw = zlib_decompress_up_to(
        parsed.idat.data(), parsed.idat.size(),
        (static_cast<size_t>(parsed.width) * bpp + 1) * parsed.height);
    const std::vector<uint8_t> unpacked = unfilter_scanlines(raw, parsed.width, parsed.height, bpp);
    const size_t count = static_cast<size_t>(parsed.width) * parsed.height;
    RgbaImage out;
    out.width = parsed.width;
    out.height = parsed.height;
    out.rgba.resize(count * 4, 255);

    if (parsed.colour_type == 6) {
        out.rgba = unpacked;
    } else if (parsed.colour_type == 2) {
        for (size_t i = 0; i < count; ++i) {
            out.rgba[4 * i + 0] = unpacked[3 * i + 0];
            out.rgba[4 * i + 1] = unpacked[3 * i + 1];
            out.rgba[4 * i + 2] = unpacked[3 * i + 2];
            out.rgba[4 * i + 3] = 255;
        }
    } else if (parsed.colour_type == 3) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t idx = unpacked[i];
            const RGB c = (idx < parsed.palette.size()) ? parsed.palette[idx] : RGB{0, 0, 0};
            uint8_t a = 255;
            if (parsed.trns.has_value() && idx < parsed.trns->size()) {
                a = (*parsed.trns)[idx];
            }
            out.rgba[4 * i + 0] = c.r;
            out.rgba[4 * i + 1] = c.g;
            out.rgba[4 * i + 2] = c.b;
            out.rgba[4 * i + 3] = a;
        }
    } else if (parsed.colour_type == 0) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t v = unpacked[i];
            out.rgba[4 * i + 0] = v;
            out.rgba[4 * i + 1] = v;
            out.rgba[4 * i + 2] = v;
            out.rgba[4 * i + 3] = 255;
        }
    } else if (parsed.colour_type == 4) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t v = unpacked[2 * i + 0];
            out.rgba[4 * i + 0] = v;
            out.rgba[4 * i + 1] = v;
            out.rgba[4 * i + 2] = v;
            out.rgba[4 * i + 3] = unpacked[2 * i + 1];
        }
    }
    return out;
}

RgbaImage read_rgba(const std::vector<uint8_t>& data) {
    return read_rgba(data.data(), data.size());
}

RgbaImage load_rgba(const std::string& path) {
    return read_rgba(read_file_bytes(path));
}

} // namespace vchat::png8
