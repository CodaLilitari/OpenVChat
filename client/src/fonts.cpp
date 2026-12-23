// OpenVChat SDL3 Client — letters for the window: every language the computer has fonts for, and emoji.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "fonts.hpp"

#ifdef OPENVCHAT_HAS_IMGUI

#include "emoji.hpp"
#include "text.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#elif defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/mman.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

#ifndef __EMSCRIPTEN__
// ImGui reads fonts with stb_truetype, but keeps it to itself. This copy only looks what is in them. It is
// in a namespace because ImGui declares some of the same names, and brings in no headers of its own.
#  include <assert.h>
#  include <math.h>
#  include <stdlib.h>
#  include <string.h>
#  if defined(_MSC_VER)
#    pragma warning(push, 0)
#    pragma warning(disable : 4505)
#  else
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wunused-function"
#  endif
#  define STBTT_STATIC
#  define STB_TRUETYPE_IMPLEMENTATION
namespace stb {
#  include <imstb_truetype.h>
}
#  if defined(_MSC_VER)
#    pragma warning(pop)
#  else
#    pragma GCC diagnostic pop
#  endif
#endif

namespace fs = std::filesystem;

namespace openvchat::fonts {

namespace {

ImFont* faces[kFaces]{};

// Emoji ----------------------------------------------------------------------------------------------

// Signs that are ordinary text, such as ❤ without U+FE0F, are drawn only if no font has them.
std::set<uint32_t>& drawn_instead() {
    static std::set<uint32_t> letters;
    return letters;
}

// Black hearts would vanish on a dark window, so what is dark at its edge gets a light rim.
std::vector<uint8_t> visible_on_dark(uint32_t letter, int size) {
    auto picture = emoji::draw(letter, size);
    const auto at = [&](int x, int y) { return picture.data() + static_cast<size_t>(y * size + x) * 4u; };
    const auto clear = [&](int x, int y) { return x < 0 || y < 0 || x >= size || y >= size || at(x, y)[3] < 128; };
    if (picture.empty()) return picture;
    long light = 0, edge = 0;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (clear(x, y) || !(clear(x - 1, y) || clear(x + 1, y) || clear(x, y - 1) || clear(x, y + 1))) continue;
            const uint8_t* p = at(x, y);
            light += (p[0] * 2 + p[1] * 5 + p[2]) / 8;
            ++edge;
        }
    }
    const int rim = std::max(1, size / 20);
    if (edge == 0 || light / edge > 80 || size < 8) return picture;

    const int inner = size - rim * 2;
    const auto small = emoji::draw(letter, inner);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const auto alpha = [&](int sx, int sy) {
                return sx < 0 || sy < 0 || sx >= inner || sy >= inner ? 0
                    : small[static_cast<size_t>(sy * inner + sx) * 4u + 3u];
            };
            int around = 0;
            for (int dy = -rim; dy <= rim; ++dy) {
                for (int dx = -rim; dx <= rim; ++dx) {
                    if (dx * dx + dy * dy <= rim * rim) around = std::max<int>(around, alpha(x - rim + dx, y - rim + dy));
                }
            }
            uint8_t* p = at(x, y);
            const int a = alpha(x - rim, y - rim);
            for (int c = 0; c < 3; ++c) {
                const int own = a ? small[static_cast<size_t>((y - rim) * inner + x - rim) * 4u + static_cast<size_t>(c)] : 0;
                p[c] = static_cast<uint8_t>((own * a + 215 * (255 - a)) / 255);
            }
            p[3] = static_cast<uint8_t>(std::max(a, around));
        }
    }
    return picture;
}

bool has_emoji(ImFontAtlas*, ImFontConfig*, ImWchar letter) {
    const auto look = emoji::look(letter);
    return look == emoji::Look::Picture || look == emoji::Look::Hidden || drawn_instead().count(letter) > 0;
}

bool bake_emoji(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void*, ImWchar letter,
                ImFontGlyph* glyph, float* only_advance) {
    if (!has_emoji(atlas, src, letter)) return false;
    const bool hidden = emoji::look(letter) == emoji::Look::Hidden;
    const float side = std::floor(baked->Size), gap = std::round(baked->Size * 0.06f);
    const float advance = hidden ? 0.0f : side + gap * 2.0f;
    if (only_advance) {
        *only_advance = advance;
        return true;
    }
    glyph->Codepoint = letter;
    glyph->AdvanceX = advance;
    if (hidden) return true;
    const float density = src->RasterizerDensity * baked->RasterizerDensity;
    const int pixels = std::clamp(static_cast<int>(side * density), 1, 512);
    const auto picture = visible_on_dark(letter, pixels);
    if (picture.empty()) return false;
    const ImFontAtlasRectId place = ImFontAtlasPackAddRect(atlas, pixels, pixels);
    if (place == ImFontAtlasRectId_Invalid) return false;
    glyph->X0 = gap;
    glyph->Y0 = std::floor((baked->Size - side) * 0.5f);
    glyph->X1 = glyph->X0 + static_cast<float>(pixels) / density;
    glyph->Y1 = glyph->Y0 + static_cast<float>(pixels) / density;
    glyph->Visible = true;
    glyph->Colored = true;
    glyph->PackId = place;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, glyph, ImFontAtlasPackGetRect(atlas, place), picture.data(),
                                       ImTextureFormat_RGBA32, pixels * 4);
    return true;
}

const ImFontLoader* emoji_loader() {
    static const ImFontLoader loader = [] {
        ImFontLoader l;
        l.Name = "OpenVChat emoji";
        l.FontSrcContainsGlyph = has_emoji;
        l.FontBakedLoadGlyph = bake_emoji;
        return l;
    }();
    return &loader;
}

// A new font, or more letters for the last one.
ImFont* add_loader(const ImFontLoader* loader, bool merge, int number = 0) {
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    cfg.FontLoader = loader;
    cfg.FontNo = static_cast<ImU32>(number);
    ImStrncpy(cfg.Name, loader->Name, IM_COUNTOF(cfg.Name));
    return ImGui::GetIO().Fonts->AddFont(&cfg);
}

#ifdef __EMSCRIPTEN__

// The browser's letters ------------------------------------------------------------------------------
//
// A page cannot read the computer's fonts, but it can draw with them, in every language.

// The faces, in the order of Face, as the browser knows them. $ is their size.
constexpr const char* kStyles[kFaces] = {
    "$ system-ui, \"Segoe UI\", Roboto, sans-serif",
    "$ Tahoma, Verdana, \"DejaVu Sans\", sans-serif",
    "$ Arial, \"Liberation Sans\", Helvetica, sans-serif",
    "bold $ Arial, \"Liberation Sans\", Helvetica, sans-serif",
    "italic $ Arial, \"Liberation Sans\", Helvetica, sans-serif",
};

EM_JS(double, browser_measure, (const char* style, const char* letter, double em, int what), {
    if (!Module.letters) {
        const canvas = typeof OffscreenCanvas == 'undefined' ? document.createElement('canvas') : new OffscreenCanvas(8, 8);
        Module.letters = canvas.getContext('2d', {willReadFrequently: true});
    }
    Module.letters.font = UTF8ToString(style).replace('$', em + 'px');
    const m = Module.letters.measureText(UTF8ToString(letter));
    return what == 0 ? m.width
        : what == 1 ? (m.fontBoundingBoxAscent || em * 0.93) : (m.fontBoundingBoxDescent || em * 0.24);
});

EM_JS(void, browser_draw, (const char* style, const char* letter, double em, double x, double y, int w, int h, uint8_t* out), {
    const c = Module.letters;
    c.canvas.width = w;                 // this also clears it
    c.canvas.height = h;
    c.font = UTF8ToString(style).replace('$', em + 'px');
    c.fillStyle = '#fff';
    c.fillText(UTF8ToString(letter), x, y);
    HEAPU8.set(c.getImageData(0, 0, w, h).data, out);
});

// The em that makes a line of text `size` high.
double em_for(const char* style, float size) {
    static std::map<const char*, double> lines;
    double& line = lines[style];
    if (line <= 0.0) line = browser_measure(style, "M", 100.0, 1) + browser_measure(style, "M", 100.0, 2);
    return static_cast<double>(size) * 100.0 / (line > 0.0 ? line : 120.0);
}

bool browser_has(ImFontAtlas*, ImFontConfig*, ImWchar letter) {
    const auto look = emoji::look(letter);
    return letter >= 0x20 && letter != 0x7F && look != emoji::Look::Picture && look != emoji::Look::Hidden;
}

bool browser_metrics(ImFontAtlas*, ImFontConfig* src, ImFontBaked* baked, void*) {
    const char* style = kStyles[src->FontNo];
    const double em = em_for(style, baked->Size);
    baked->Ascent = static_cast<float>(std::ceil(browser_measure(style, "M", em, 1)));
    baked->Descent = -static_cast<float>(std::ceil(browser_measure(style, "M", em, 2)));
    return true;
}

bool browser_bake(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void*, ImWchar letter,
                  ImFontGlyph* glyph, float* only_advance) {
    if (!browser_has(atlas, src, letter)) return false;
    std::string utf8;
    text::append_letter(utf8, letter);
    const char* style = kStyles[src->FontNo];
    const double em = em_for(style, baked->Size);
    const float advance = static_cast<float>(browser_measure(style, utf8.c_str(), em, 0));
    if (only_advance) {
        *only_advance = advance;
        return true;
    }
    glyph->Codepoint = letter;
    glyph->AdvanceX = advance;
    const float density = src->RasterizerDensity * baked->RasterizerDensity;
    const int pad = static_cast<int>(std::ceil(em * density * 0.3));
    const int w = static_cast<int>(std::ceil(advance * density)) + pad * 2;
    const int h = static_cast<int>(std::ceil(baked->Size * density)) + pad * 2;
    std::vector<uint8_t> all(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    browser_draw(style, utf8.c_str(), em * density, pad, pad + baked->Ascent * density, w, h, all.data());
    int left = w, right = -1, top = h, bottom = -1;
    bool coloured = false;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = all.data() + static_cast<size_t>(y * w + x) * 4u;
            if (p[3] == 0) continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
            coloured = coloured || (p[3] > 128 && (p[0] < 200 || p[1] < 200 || p[2] < 200));
        }
    }
    if (right < 0) return true;                             // a kind of space
    const ImFontAtlasRectId place = ImFontAtlasPackAddRect(atlas, right - left + 1, bottom - top + 1);
    if (place == ImFontAtlasRectId_Invalid) return false;
    glyph->X0 = static_cast<float>(left - pad) / density;
    glyph->Y0 = static_cast<float>(top - pad) / density;
    glyph->X1 = static_cast<float>(right + 1 - pad) / density;
    glyph->Y1 = static_cast<float>(bottom + 1 - pad) / density;
    glyph->Visible = true;
    glyph->Colored = coloured;
    glyph->PackId = place;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, glyph, ImFontAtlasPackGetRect(atlas, place),
                                       all.data() + static_cast<size_t>(top * w + left) * 4u, ImTextureFormat_RGBA32, w * 4);
    return true;
}

const ImFontLoader* browser_loader() {
    static const ImFontLoader loader = [] {
        ImFontLoader l;
        l.Name = "The browser's fonts";
        l.FontSrcContainsGlyph = browser_has;
        l.FontBakedInit = browser_metrics;
        l.FontBakedLoadGlyph = browser_bake;
        return l;
    }();
    return &loader;
}

#else

// The computer's fonts -------------------------------------------------------------------------------

// A file as memory; the system reads only the parts that are used, which matters as some have 20 MB.
struct Mapped {
    const uint8_t* data = nullptr;
    size_t size = 0;
};

Mapped map_file(const fs::path& path) {
    Mapped m;
#ifdef _WIN32
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return m;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) && size.QuadPart > 12 && size.QuadPart < 0x7FFFFFFF) {
        if (const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
            m.data = static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
            if (m.data) m.size = static_cast<size_t>(size.QuadPart);
            CloseHandle(mapping);
        }
    }
    CloseHandle(file);
#else
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) return m;
    struct stat st{};
    if (::fstat(file, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 12 && st.st_size < 0x7FFFFFFF) {
        void* p = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, file, 0);
        if (p != MAP_FAILED) {
            m.data = static_cast<const uint8_t*>(p);
            m.size = static_cast<size_t>(st.st_size);
        }
    }
    ::close(file);
#endif
    return m;
}

void unmap(const Mapped& m) {
    if (!m.data) return;
#ifdef _WIN32
    UnmapViewOfFile(m.data);
#else
    ::munmap(const_cast<uint8_t*>(m.data), m.size);
#endif
}

// Which font in the file has all these letters, with outlines that ImGui can draw? -1 for none.
int face_with(const Mapped& m, const std::vector<uint32_t>& letters) {
    const auto tag = [&](size_t at) { return at + 4 <= m.size ? std::string(reinterpret_cast<const char*>(m.data) + at, 4) : ""; };
    const auto big16 = [&](size_t at) { return at + 2 <= m.size ? m.data[at] * 256u + m.data[at + 1] : 0u; };
    const auto big32 = [&](size_t at) { return big16(at) * 65536u + big16(at + 2); };
    const bool collection = tag(0) == "ttcf";
    const uint32_t faces = collection ? std::min(big32(8), 64u) : 1u;
    for (uint32_t face = 0; face < faces; ++face) {
        const size_t start = collection ? big32(12 + size_t{face} * 4) : 0;
        bool outlines = false, sound = true;
        for (uint32_t i = 0; i < big16(start + 4); ++i) {
            const size_t row = start + 12 + size_t{i} * 16;
            const std::string name = tag(row);
            outlines = outlines || name == "glyf" || name == "CFF ";
            sound = sound && size_t{big32(row + 8)} + big32(row + 12) <= m.size;
        }
        stb::stbtt_fontinfo info{};
        if (outlines && sound && stb::stbtt_InitFont(&info, m.data, static_cast<int>(start)) &&
            std::all_of(letters.begin(), letters.end(), [&](uint32_t letter) {
                return stb::stbtt_FindGlyphIndex(&info, static_cast<int>(letter)) != 0;
            })) return static_cast<int>(face);
    }
    return -1;
}

std::string environment(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

std::vector<fs::path> font_folders() {
    std::vector<fs::path> out;
#if defined(_WIN32)
    const std::string windows = environment("WINDIR"), local = environment("LOCALAPPDATA");
    out.push_back(fs::path(windows.empty() ? "C:\\Windows" : windows) / "Fonts");
    if (!local.empty()) out.push_back(fs::path(local) / "Microsoft/Windows/Fonts");
#elif defined(__APPLE__)
    out = {"/System/Library/Fonts", "/Library/Fonts"};
    if (const std::string home = environment("HOME"); !home.empty()) out.push_back(fs::path(home) / "Library/Fonts");
#else
    std::string shared = environment("XDG_DATA_DIRS"), own = environment("XDG_DATA_HOME");
    const std::string home = environment("HOME");
    if (shared.empty()) shared = "/usr/local/share:/usr/share";
    if (own.empty() && !home.empty()) own = home + "/.local/share";
    for (std::string all = shared + ":" + own + ":"; !all.empty();) {
        const size_t end = all.find(':');
        if (end > 0) out.push_back(fs::path(all.substr(0, end)) / "fonts");
        all.erase(0, end + 1);
    }
    out.push_back("/usr/share/fonts");
    out.push_back("/run/current-system/sw/share/X11/fonts");        // NixOS
    if (!home.empty()) out.push_back(fs::path(home) / ".fonts");
#endif
    return out;
}

// What a window's own font must have; the last two are é and я.
const std::vector<uint32_t> kUsual = {'A', 'z', 0xE9, 0x44F};

// Good ones, in the order in which they are tried; all others come after them.
const char* const kGood[] = {
#if defined(_WIN32)
    "segoeui.ttf", "tahoma.ttf", "arial.ttf",
    "seguisym.ttf", "msyh.ttc", "yugothm.ttc", "msgothic.ttc", "malgun.ttf", "msjh.ttc", "simsun.ttc",
    "leelawui.ttf", "nirmala.ttc", "nirmala.ttf", "ebrima.ttf", "gadugi.ttf", "sylfaen.ttf", "seguiemj.ttf",
#elif defined(__APPLE__)
    "arial.ttf", "helvetica.ttc", "helveticaneue.ttc",
    "arial unicode.ttf", "apple symbols.ttf", "hiragino sans gb.ttc", "applesdgothicneo.ttc", "stheiti light.ttc",
#else
    "notosans-regular.ttf", "notosans[wdth,wght].ttf", "adwaitasans-regular.ttf", "ubuntu[wdth,wght].ttf",
    "ubuntu-r.ttf", "dejavusans.ttf", "liberationsans-regular.ttf", "opensans-regular.ttf", "roboto-regular.ttf",
    "freesans.ttf", "arimo-regular.ttf",
    "notosanssymbols2-regular.ttf", "notosanssymbols-regular.ttf", "notosanscjk-regular.ttc",
    "notosanscjk-vf.ttc", "notosanscjksc-regular.otf", "sourcehansans-regular.ttc", "droidsansfallbackfull.ttf",
    "wqy-microhei.ttc", "ipagp.ttf", "nanumgothic.ttf", "symbola_hint.ttf", "symbola.ttf", "unifont.ttf",
#endif
};

struct FontFile {
    fs::path path;
    std::string name;           // in small letters; what is not ASCII does not matter
    int rank = 0;               // small is good
    Mapped file;                // for as long as the program runs, once it is in use
    int number = 0;             // the font in the file
    bool everywhere = false;    // every face has its letters by now
};

// Arial, by the names it has on Windows, on a Mac and on Linux, and what is most like it.
struct Family {
    const char* regular;
    const char* bold;
    const char* italic;
};
const Family kArial[] = {
    {"arial.ttf", "arialbd.ttf", "ariali.ttf"},
    {"arial.ttf", "arial bold.ttf", "arial italic.ttf"},
    {"arial.ttf", "arial_bold.ttf", "arial_italic.ttf"},
    {"liberationsans-regular.ttf", "liberationsans-bold.ttf", "liberationsans-italic.ttf"},
    {"arimo-regular.ttf", "arimo-bold.ttf", "arimo-italic.ttf"},
    {"freesans.ttf", "freesansbold.ttf", "freesansoblique.ttf"},
    {"notosans-regular.ttf", "notosans-bold.ttf", "notosans-italic.ttf"},
    {"dejavusans.ttf", "dejavusans-bold.ttf", "dejavusans-oblique.ttf"},
};

std::string plain_name(const fs::path& path) {
    const fs::path name = path.filename();
    std::string out;
    for (const auto c : name.native()) {
        out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c > 0 && c < 0x7F ? static_cast<char>(c) : '?');
    }
    return out;
}

std::vector<FontFile>& all_fonts() {
    static std::vector<FontFile> fonts = [] {
        std::vector<FontFile> out;
        std::set<fs::path> folders;
        for (const auto& folder : font_folders()) {
            std::error_code ec;
            const fs::path real = fs::canonical(folder, ec);
            if (ec || !folders.insert(real).second) continue;
            for (fs::recursive_directory_iterator it(real, fs::directory_options::skip_permission_denied, ec), end;
                 !ec && it != end && out.size() < 20000; it.increment(ec)) {
                if (it.depth() > 6) it.disable_recursion_pending();
                const std::string name = plain_name(it->path());
                const std::string kind = name.size() > 4 ? name.substr(name.size() - 4) : "";
                if (kind != ".ttf" && kind != ".ttc" && kind != ".otf") continue;
                const auto good = std::find(std::begin(kGood), std::end(kGood), name);
                int rank = static_cast<int>(good - std::begin(kGood));
                if (good == std::end(kGood)) {
                    const auto has = [&](const char* word) { return name.find(word) != std::string::npos; };
                    if (!has("sans") && !has("gothic")) rank += 1;
                    if (!has("regular")) rank += 2;
                    if (has("bold") || has("italic") || has("oblique") || has("black") || has("light") ||
                        has("thin") || has("mono") || has("cond")) rank += 4;
                }
                out.push_back({it->path(), name, rank, {}, 0, false});
            }
        }
        std::sort(out.begin(), out.end(), [](const FontFile& a, const FontFile& b) {
            return a.rank != b.rank ? a.rank < b.rank : a.path < b.path;
        });
        return out;
    }();
    return fonts;
}

// Has it all these letters?
bool open_font(FontFile& font, const std::vector<uint32_t>& letters) {
    const Mapped m = font.file.data ? font.file : map_file(font.path);
    const int number = m.data ? face_with(m, letters) : -1;
    if (number < 0) {
        if (!font.file.data) unmap(m);
        return false;
    }
    font.file = m;
    font.number = number;
    return true;
}

// A new font, or more letters for the one given.
ImFont* add_font(const FontFile& font, const ImFontLoader* loader, ImFont* into = nullptr) {
    ImFontConfig cfg;
    cfg.MergeMode = into != nullptr;
    cfg.DstFont = into;
    cfg.FontNo = static_cast<ImU32>(font.number);
    cfg.FontDataOwnedByAtlas = false;
    cfg.FontLoader = loader;
    ImStrncpy(cfg.Name, font.name.c_str(), IM_COUNTOF(cfg.Name));
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<uint8_t*>(font.file.data),
                                                      static_cast<int>(font.file.size), 0.0f, &cfg);
}

#ifdef _WIN32
// Wine lends its programs typefaces for names that no file has. On Windows itself the files are there.
bool lent_font(const wchar_t* family, bool bold, bool italic, FontFile& out) {
    static std::deque<std::vector<uint8_t>> all;            // they stay in use
    const HDC dc = CreateCompatibleDC(nullptr);
    const HFONT font = CreateFontW(-13, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, italic, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                   DEFAULT_PITCH | FF_SWISS, family);
    std::vector<uint8_t> data;
    if (dc && font) {
        const HGDIOBJ before = SelectObject(dc, font);
        const DWORD size = GetFontData(dc, 0, 0, nullptr, 0);
        if (size > 100 && size <= 32u * 1024u * 1024u) {    // GDI_ERROR is larger
            data.resize(size);
            if (GetFontData(dc, 0, 0, data.data(), size) != size) data.clear();
        }
        SelectObject(dc, before);
    }
    if (font) DeleteObject(font);
    if (dc) DeleteDC(dc);
    const int number = data.empty() ? -1 : face_with({data.data(), data.size()}, kUsual);
    if (number < 0) return false;
    all.push_back(std::move(data));
    out.file = {all.back().data(), all.back().size()};
    out.number = number;
    out.name = "lent by Wine";
    return true;
}
#endif

// The first font comes before the emoji, but some have one-colour versions of them.
const ImFontLoader* without_emoji() {
    static const ImFontLoader loader = [] {
        ImFontLoader l = *ImFontAtlasGetFontLoaderForStbTruetype();
        l.Name = "stb_truetype without emoji";
        l.FontSrcContainsGlyph = [](ImFontAtlas* atlas, ImFontConfig* src, ImWchar letter) {
            return emoji::look(letter) != emoji::Look::Picture &&
                   ImFontAtlasGetFontLoaderForStbTruetype()->FontSrcContainsGlyph(atlas, src, letter);
        };
        l.FontBakedLoadGlyph = [](ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void* data, ImWchar letter,
                                  ImFontGlyph* glyph, float* only_advance) {
            return emoji::look(letter) != emoji::Look::Picture &&
                   ImFontAtlasGetFontLoaderForStbTruetype()->FontBakedLoadGlyph(atlas, src, baked, data, letter, glyph,
                                                                               only_advance);
        };
        return l;
    }();
    return &loader;
}

// What nobody had so far --------------------------------------------------------------------------------

std::deque<uint32_t> wanted;            // looked for, the first one now
std::set<uint32_t> hopeless;            // no font has these
size_t looking_at = 0;                  // how far through all_fonts()

bool note_missing(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked*, void*, ImWchar letter, ImFontGlyph*, float*) {
    if (letter < 0xA0 || hopeless.count(letter) || wanted.size() >= 64) return false;
    if (std::find(wanted.begin(), wanted.end(), letter) != wanted.end()) return false;
    for (ImFontConfig* other : src->DstFont->Sources) {     // fonts that were added later come after this one
        const ImFontLoader* loader = other->FontLoader ? other->FontLoader : atlas->FontLoader;
        if (other != src && loader->FontSrcContainsGlyph(atlas, other, letter)) return false;
    }
    wanted.push_back(letter);
    return false;
}

const ImFontLoader* missing_loader() {
    static const ImFontLoader loader = [] {
        ImFontLoader l;
        l.Name = "What is missing";
        l.FontSrcContainsGlyph = [](ImFontAtlas*, ImFontConfig*, ImWchar) { return false; };
        l.FontBakedLoadGlyph = note_missing;
        return l;
    }();
    return &loader;
}

#endif // !__EMSCRIPTEN__

} // namespace

void load() {
    drawn_instead().clear();
    std::fill(std::begin(faces), std::end(faces), nullptr);
#ifdef __EMSCRIPTEN__
    for (int i = 0; i < kFaces; ++i) {
        faces[i] = add_loader(browser_loader(), false, i);
        add_loader(emoji_loader(), true);
    }
#else
    wanted.clear();
    hopeless.clear();
    looking_at = 0;
    auto& fonts = all_fonts();
    for (auto& font : fonts) font.everywhere = false;
    const auto set = [](Face which, ImFont* font) {
        if (!font) return;
        faces[static_cast<int>(which)] = font;
        add_loader(emoji_loader(), true);
        add_loader(missing_loader(), true);
    };
    const auto named = [&](const char* name) {
        const auto it = std::find_if(fonts.begin(), fonts.end(),
                                     [&](FontFile& f) { return f.name == name && open_font(f, kUsual); });
        return it == fonts.end() ? nullptr : &*it;
    };
    const auto use = [&](Face which, const FontFile* font) {
        if (font) set(which, add_font(*font, without_emoji()));
    };

    const auto first = std::find_if(fonts.begin(), fonts.end(), [](FontFile& f) { return open_font(f, kUsual); });
    if (first != fonts.end()) use(Face::Window, &*first);
#ifdef _WIN32
    FontFile lent;
    if (!faces[0] && lent_font(L"Tahoma", false, false, lent)) use(Face::Window, &lent);
#endif
    if (!faces[0]) set(Face::Window, ImGui::GetIO().Fonts->AddFontDefaultVector());

    use(Face::Classic, named("tahoma.ttf"));
    for (const Family& family : kArial) {
        const FontFile* regular = named(family.regular);
        const FontFile* bold = regular ? named(family.bold) : nullptr;
        if (!bold) continue;
        use(Face::Chat, regular);
        use(Face::ChatBold, bold);
        use(Face::ChatItalic, named(family.italic));
        break;
    }
#ifdef _WIN32
    struct Lent { Face which; const wchar_t* family; bool bold, italic; };
    for (const Lent& l : {Lent{Face::Classic, L"Tahoma", false, false}, Lent{Face::Chat, L"Arial", false, false},
                          Lent{Face::ChatBold, L"Arial", true, false}, Lent{Face::ChatItalic, L"Arial", false, true}}) {
        if (!faces[static_cast<int>(l.which)] && lent_font(l.family, l.bold, l.italic, lent)) use(l.which, &lent);
    }
#endif
#endif
}

ImFont* face(Face which) {
    ImFont* chat = faces[static_cast<int>(Face::Chat)];
    ImFont* font = faces[static_cast<int>(which)];
    if (!font && which != Face::Window) font = chat;
    return font ? font : faces[0];
}

void find_missing() {
#ifndef __EMSCRIPTEN__
    using Clock = std::chrono::steady_clock;
    // Four thousandths of a second at a time, or more where frames take long anyway.
    const auto until = Clock::now() + std::chrono::microseconds(4000 + static_cast<int>(ImGui::GetIO().DeltaTime * 3e5f));
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    auto& fonts = all_fonts();
    while (!wanted.empty()) {
        const uint32_t letter = wanted.front();
        const auto full = [](const ImFont* font) { return font->Sources.Size >= 15; };      // ImGui's limit is 16
        if (looking_at >= fonts.size() || std::all_of(atlas->Fonts.begin(), atlas->Fonts.end(), full)) {
            hopeless.insert(letter);
            wanted.pop_front();
            looking_at = 0;
            if (emoji::look(letter) == emoji::Look::Text) {
                drawn_instead().insert(letter);
                for (ImFont* font : atlas->Fonts) ImFontAtlasFontDiscardBakes(atlas, font, 0);
            }
            continue;
        }
        if (Clock::now() > until) return;                   // the rest in the next frame
        FontFile& next = fonts[looking_at++];
        if (next.everywhere || !open_font(next, {letter})) continue;
        next.everywhere = true;
        for (ImFont* font : atlas->Fonts) {
            const bool has_it = std::any_of(font->Sources.begin(), font->Sources.end(),
                                            [&](const ImFontConfig* src) { return src->FontData == next.file.data; });
            if (!has_it && !full(font)) add_font(next, nullptr, font);
        }
        wanted.clear();                                     // it may have the others too; if not, they come back
        looking_at = 0;
        return;
    }
#endif
}

} // namespace openvchat::fonts

#endif // OPENVCHAT_HAS_IMGUI
