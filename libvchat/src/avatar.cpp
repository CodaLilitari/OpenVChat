// OpenVChat libvchat — V-Chat 2.0 avatars and gesture timelines.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/avatar.hpp"

#include <cstring>
#include <stdexcept>

namespace vchat::avatar {

const std::array<const char*, kFrameCount> kFrameNames = {
    "Front", "Back", "Idle A", "Idle B", "Happy", "Wave A", "Wave B",
    "Sad", "Angry", "Shrug", "Flirt A", "Flirt B", "Silly 1 A", "Silly 1 B",
    "Silly 2 A", "Silly 2 B", "Silly 3 A", "Silly 3 B", "Silly 4 A", "Silly 4 B"
};

const std::array<int, kFrameCount> kEditorSlot = {
    0, 1, 2, 3, 4, 8, 9, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19
};

namespace {

std::vector<GestureStep> alternate(int a, int b, uint32_t every, uint32_t until) {
    std::vector<GestureStep> steps;
    steps.push_back({1, a});
    uint32_t t = every;
    int current = b;
    while (t < until) {
        steps.push_back({t, current});
        current = (current == b) ? a : b;
        t += every;
    }
    steps.push_back({until, FRONT});
    return steps;
}

std::vector<Gesture> build_gestures() {
    return {
        {"Idle A",  {{1, IDLE_A}, {1000, FRONT}}},
        {"Idle B",  {{1, IDLE_B}, {500, FRONT}}},
        {"Happy",   {{1, HAPPY}, {4000, FRONT}}},
        {"Wave",    alternate(WAVE_A, WAVE_B, 500, 2000)},
        {"Sad",     {{1, SAD}, {5000, FRONT}}},
        {"Angry",   {{1, ANGRY}, {5000, FRONT}}},
        {"Shrug",   {{1, SHRUG}, {2000, FRONT}}},
        {"Flirt",   {{1, FLIRT_A}, {500, FLIRT_B}, {3500, FRONT}}},
        {"Silly 1", {{1, SILLY_1A}, {500, SILLY_1B}, {3500, FRONT}}},
        {"Silly 2", alternate(SILLY_2A, SILLY_2B, 125, 2000)},
        {"Silly 3", alternate(SILLY_3A, SILLY_3B, 250, 2000)},
        {"Silly 4", alternate(SILLY_4A, SILLY_4B, 500, 3000)},
    };
}

} // namespace

uint32_t Gesture::length_ms() const {
    return steps.empty() ? 0 : steps.back().ms;
}

int Gesture::frame_at(uint32_t ms) const {
    int f = FRONT;
    for (const auto& step : steps) {
        if (ms >= step.ms) {
            f = step.frame;
        }
    }
    return f;
}

const std::vector<Gesture>& gestures() {
    static const std::vector<Gesture> kGestures = build_gestures();
    return kGestures;
}

const Gesture* find_gesture(const std::string& name) {
    const std::string low = ascii_lower(name);
    const auto& all = gestures();
    for (const auto& g : all) {
        if (ascii_lower(g.name) == low) {
            return &g;
        }
    }
    // Map IRC action phrases and shorthand names to gestures.
    if (low == "waves" || low == "wave") return &all[3];
    if (low == "smiles" || low == "smile" || low == "happy") return &all[2];
    if (low == "flirts" || low == "flirt") return &all[7];
    if (low == "shrugs" || low == "shrug") return &all[6];
    if (low == "looks sad" || low == "sad") return &all[4];
    if (low == "is angry" || low == "angry") return &all[5];
    if (low == "does something silly" || low == "silly") return &all[8];
    if (low == "idle a" || low == "idle_a") return &all[0];
    if (low == "idle b" || low == "idle_b") return &all[1];
    return nullptr;
}

std::vector<uint8_t> timeline_bytes() {
    BinaryWriter w;
    for (const auto& g : gestures()) {
        for (const auto& step : g.steps) {
            w.u32(step.ms);
            w.u32(static_cast<uint32_t>(19 - step.frame));
        }
        w.u32(0);
        w.u32(0);
    }
    return w.take();
}

png8::IndexedImage Avatar::frame(int n) const {
    if (n < 0 || n >= static_cast<int>(kFrameCount)) {
        throw std::out_of_range("an avatar has frames 0 to 19");
    }
    return image.crop(0, static_cast<uint32_t>(n) * kFrameSize, kFrameSize, kFrameSize);
}

std::vector<png8::IndexedImage> Avatar::frames() const {
    std::vector<png8::IndexedImage> out;
    out.reserve(kFrameCount);
    for (int n = 0; n < static_cast<int>(kFrameCount); ++n) {
        out.push_back(frame(n));
    }
    return out;
}

std::vector<uint8_t> Avatar::transparent_indices() const {
    return image.index_of(kTransparent);
}

std::vector<std::string> Avatar::problems() const {
    std::vector<std::string> found;
    if (image.width != kWidth || image.height != kHeight) {
        found.push_back("the image is " + std::to_string(image.width) + " x " +
                        std::to_string(image.height) + "; an avatar is " +
                        std::to_string(kWidth) + " x " + std::to_string(kHeight));
    }
    if (transparent_indices().empty()) {
        found.push_back("the palette has no pure green (0, 255, 0), so nothing will be transparent");
    }
    if (image.alpha.has_value()) {
        found.push_back("the PNG has a tRNS chunk; V-Chat's own avatars have none, so it is untested");
    }
    return found;
}

png8::IndexedImage Avatar::contact_sheet(int columns) const {
    if (columns <= 0) columns = 5;
    const uint32_t cols = static_cast<uint32_t>(columns);
    const uint32_t rows = (kFrameCount + cols - 1) / cols;
    const uint32_t width = cols * kFrameSize;
    const uint32_t height = rows * kFrameSize;
    const auto greens = transparent_indices();
    const uint8_t fill = greens.empty() ? 0 : greens.front();

    png8::IndexedImage sheet;
    sheet.width = width;
    sheet.height = height;
    sheet.palette = image.palette;
    sheet.pixels.assign(static_cast<size_t>(width) * height, fill);

    for (uint32_t n = 0; n < kFrameCount; ++n) {
        const auto src = frame(static_cast<int>(n));
        const uint32_t x0 = (n % cols) * kFrameSize;
        const uint32_t y0 = (n / cols) * kFrameSize;
        for (uint32_t y = 0; y < kFrameSize; ++y) {
            std::memcpy(sheet.pixels.data() + static_cast<size_t>(y0 + y) * width + x0,
                        src.pixels.data() + static_cast<size_t>(y) * kFrameSize,
                        kFrameSize);
        }
    }
    return sheet;
}

Avatar from_frames(const std::vector<png8::IndexedImage>& frames) {
    if (frames.size() != kFrameCount) {
        throw FormatError("an avatar needs " + std::to_string(kFrameCount) +
                          " frames, not " + std::to_string(frames.size()));
    }
    const auto& pal = frames[0].palette;
    std::vector<uint8_t> pixels;
    pixels.reserve(static_cast<size_t>(kWidth) * kHeight);
    for (size_t n = 0; n < kFrameCount; ++n) {
        const auto& f = frames[n];
        if (f.width != kFrameSize || f.height != kFrameSize) {
            throw FormatError("frame " + std::to_string(n) + " (" + kFrameNames[n] + ") is " +
                              std::to_string(f.width) + " x " + std::to_string(f.height) +
                              ", not " + std::to_string(kFrameSize) + " x " + std::to_string(kFrameSize));
        }
        if (f.palette != pal) {
            throw FormatError("frame " + std::to_string(n) + " (" + kFrameNames[n] +
                              ") has a different palette from frame 0");
        }
        pixels.insert(pixels.end(), f.pixels.begin(), f.pixels.end());
    }
    png8::IndexedImage img;
    img.width = kWidth;
    img.height = kHeight;
    img.pixels = std::move(pixels);
    img.palette = pal;
    return Avatar{std::move(img), std::nullopt};
}

Avatar read(const uint8_t* data, size_t size, std::optional<std::string> password) {
    if (png8::has_signature(data, size)) {
        return Avatar{png8::read(data, size), std::nullopt};
    }
    auto decoded = vwp::decode(data, size, std::move(password));
    return Avatar{png8::read(decoded.png), std::move(decoded.password)};
}

Avatar read(const std::vector<uint8_t>& data, std::optional<std::string> password) {
    return read(data.data(), data.size(), std::move(password));
}

Avatar load(const std::string& path, std::optional<std::string> password) {
    return read(read_file_bytes(path), std::move(password));
}

std::vector<uint8_t> to_png(const Avatar& av) {
    return png8::write(av.image, 72);
}

void save_png(const Avatar& av, const std::string& path) {
    write_file_bytes(path, to_png(av));
}

std::vector<uint8_t> to_vwp(const Avatar& av, const std::string& password,
                            std::optional<vwp::Key> key) {
    return vwp::encode(to_png(av), password, key);
}

void save_vwp(const Avatar& av, const std::string& path, const std::string& password,
              std::optional<vwp::Key> key) {
    write_file_bytes(path, to_vwp(av, password, key));
}

} // namespace vchat::avatar
