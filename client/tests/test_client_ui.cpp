// OpenVChat SDL3 Client — the window's letters, emoji and text fields, drawn without a window.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
//
//     test_client_ui [folder for pictures of what it drew]
//
// On every system, so that the pictures show what its own fonts look like.
#include "accessibility.hpp"
#include "emoji.hpp"
#include "fonts.hpp"
#include "renderer_classic.hpp"
#include "text.hpp"
#include "ui_emoji.hpp"
#include "ui_imgui.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdlrenderer3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <set>
#include <string>

using namespace openvchat;

namespace {

int failures = 0;

void check(bool ok, const char* what, int line, const std::string& more = "") {
    if (ok) return;
    ++failures;
    std::cerr << "FAIL line " << line << ": " << what << (more.empty() ? "" : "   got: ") << more << "\n";
}
#define CHECK(x) check((x), #x, __LINE__)
void check_is(const std::string& got, const std::string& wanted, const char* what, int line) {
    check(got == wanted, what, line, got);
}
#define CHECK_IS(got, wanted) check_is((got), (wanted), #got " == " #wanted, __LINE__)

void test_emoji() {
    // Whole sequences are one letter in the window, and come back as they should be written.
    for (const char* one : {"🖤", "👩‍🚀", "🇺🇦", "👍🏽", "❤️", "1️⃣", "👨‍👩‍👧", "🏴󠁧󠁢󠁳󠁣󠁴󠁿", "🏳️‍🌈", "👩🏿‍❤️‍👩🏻"}) {
        const std::string packed = emoji::packed(one);
        check(text::letters(packed).size() == 1, "one letter", __LINE__, one);
        CHECK_IS(emoji::unpacked(packed), std::string(one));
        const auto picture = emoji::draw(text::letters(packed)[0], 20);
        CHECK(picture.size() == 20 * 20 * 4);
        check(std::any_of(picture.begin(), picture.end(), [](uint8_t b) { return b != 0; }), "drawn", __LINE__, one);
    }
    CHECK_IS(emoji::unpacked(emoji::packed("Привет 🖤!")), std::string("Привет 🖤!"));
    CHECK_IS(emoji::unpacked(emoji::packed("🏳‍🌈")), std::string("🏳️‍🌈"));     // written without its U+FE0F
    // Ordinary text stays that, and so does what only looks like one of our letters.
    for (const char* plain : {"© 2026 ™ 1 # * ❤ ☺", "Привет, мир!", "", "🖤︎"}) CHECK_IS(emoji::packed(plain), std::string(plain));
    CHECK_IS(emoji::packed("\xF0\xB4\x80\x80"), std::string("\uFFFD"));
    CHECK_IS(emoji::packed("🫪‍🖤").substr(0, 0), std::string());                      // no crash on nonsense

    CHECK_IS(emoji::with_codes_replaced("I :heart: it, 10:30:45 :black_heart: :nothing: :"),
             std::string("I ❤️ it, 10:30:45 🖤 :nothing: :"));
    CHECK_IS(emoji::spoken("Hi 🖤🖤🖤 there 👋🏽"), std::string("Hi black heart  there waving hand "));
    CHECK_IS(emoji::as_smileys("🙂 ❤️ 👩‍🚀 ok"), std::string(":) <3 :woman_astronaut: ok"));

    const auto first = [](const char* query) {
        const auto found = emoji::search(query);
        return found.empty() ? std::string("nothing") : emoji::list()[found[0]].chars;
    };
    CHECK_IS(first("black heart"), std::string("🖤"));
    CHECK_IS(first("черное сердце"), std::string("🖤"));
    CHECK_IS(first("СЕРДЦЕ чёрное"), std::string("🖤"));
    CHECK_IS(first("ёлка"), std::string("🌲"));
    CHECK_IS(first("flag ukr"), std::string("🇺🇦"));
    CHECK_IS(first("собака"), std::string("🐕"));
    CHECK_IS(first("кіт"), std::string("🐈"));
    CHECK_IS(first("qwertyuiop"), std::string("nothing"));
    std::set<std::string> all;
    for (const auto& e : emoji::list()) {
        CHECK(e.group < emoji::groups().size() && !e.name.empty());
        for (const auto& chars : e.tones) all.insert(chars);
        all.insert(e.chars);
    }
    CHECK(all.size() > 3000);
    for (const auto& chars : all) {
        if (text::letters(emoji::packed(chars)).size() != 1) check(false, "every emoji in the list is one letter", __LINE__, chars);
    }
}

void test_language() {
    CHECK_IS(text::language("Ivan says: Привет"), std::string("ru"));
    CHECK_IS(text::language("Їжак і лис"), std::string("uk"));
    CHECK_IS(text::language("今日は良い天気"), std::string("ja"));
    CHECK_IS(text::language("Just English 🖤"), std::string(""));
}

void test_wire() {
    const text::WireLetters usual{}, with_cyrillic{0, true, true}, only_old{0, false, false}, greek{1253, true, false};
    CHECK_IS(text::to_wire("café", usual), std::string("caf\xE9"));
    for (const char* words : {"Привет", "🖤", "日本", "Привет, café"}) CHECK_IS(text::to_wire(words, usual), std::string(words));
    CHECK_IS(text::to_wire("Привет", with_cyrillic), std::string("\xCF\xF0\xE8\xE2\xE5\xF2"));
    CHECK_IS(text::to_wire("Привет 🖤", with_cyrillic), std::string("Привет 🖤"));
    // Where nobody reads UTF-8, as much as there are letters for.
    CHECK_IS(text::to_wire("да 🖤", only_old), std::string("\xE4\xE0 :black_heart:"));
    CHECK_IS(text::to_wire("да, Zoë", only_old), std::string("\xE4\xE0, Zo?"));
    CHECK_IS(text::to_wire("ça 日本", only_old), std::string("\xE7" "a ??"));
    CHECK_IS(text::to_wire("Καλημέρα", greek), std::string("\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1"));
    CHECK_IS(text::from_wire("\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1", greek), std::string("Καλημέρα"));
}

// A window's worth of pixels, and what a person does to it.
struct Screen {
    int w, h;
    float density;              // pixels to a point
    SDL_Surface* surface;
    SDL_Renderer* renderer;

    Screen(int width, int height, float pixel_density = 1.0f) : w(width), h(height), density(pixel_density) {
        surface = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
        renderer = SDL_CreateSoftwareRenderer(surface);
        if (!renderer) {
            std::cerr << "no software renderer: " << SDL_GetError() << "\n";
            std::exit(1);
        }
    }
    ~Screen() {
        SDL_DestroyRenderer(renderer);
        SDL_DestroySurface(surface);
    }

    void frame(const std::function<ImDrawData*()>& build) const {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(static_cast<float>(w) / density, static_cast<float>(h) / density);
        io.DisplayFramebufferScale = ImVec2(density, density);
        io.DeltaTime = 1.0f / 60.0f;
        ImDrawData* data = build();
        SDL_SetRenderDrawColor(renderer, 40, 60, 90, 255);
        SDL_RenderClear(renderer);
        ClassicRenderer::draw_panels(data, renderer);
        SDL_RenderPresent(renderer);
    }

    // How many pixels are about this colour?
    int count(int r, int g, int b) const {
        int n = 0;
        for (int y = 0; y < h; ++y) {
            const auto* p = static_cast<const uint8_t*>(surface->pixels) + y * surface->pitch;
            for (int x = 0; x < w; ++x, p += 4) n += std::abs(p[0] - r) < 6 && std::abs(p[1] - g) < 6 && std::abs(p[2] - b) < 6;
        }
        return n;
    }

    void save(const std::string& folder, const std::string& name) const {
        if (!folder.empty() && !SDL_SaveBMP(surface, (std::filesystem::path(folder) / name).string().c_str())) {
            std::cerr << SDL_GetError() << "\n";
        }
    }
};

void press(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    ImGui::GetIO().AddKeyEvent(key, false);
}

void click(const ImVec2& at, const std::function<void(int)>& frames) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    frames(2);
    io.AddMouseButtonEvent(0, true);
    frames(2);
    io.AddMouseButtonEvent(0, false);
    frames(4);
}

void test_field_and_picker(const std::string& pictures) {
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    fonts::load();
    {
        Screen screen(900, 700);
        ImGui_ImplSDLRenderer3_Init(screen.renderer);
        EmojiField field;
        EmojiPicker picker;
        ClientConfig cfg;
        bool entered = false;
        ImVec2 button;
        const std::function<void(int)> frames = [&](int n) {
            for (int i = 0; i < n; ++i) {
                screen.frame([&]() {
                    fonts::find_missing();
                    ImGui::NewFrame();
                    ImGui::SetNextWindowPos(ImVec2(20, 600));
                    ImGui::SetNextWindowSize(ImVec2(700, 80));
                    ImGui::Begin("test");
                    entered = field.draw("##field", "say something", 60) || entered;
                    ImGui::SameLine();
                    picker.draw("picker", field, cfg);
                    if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
                        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                        button = ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2);
                    }
                    ImGui::End();
                    ImGui::Render();
                    return ImGui::GetDrawData();
                });
            }
        };
        ImGuiIO& io = ImGui::GetIO();
        const auto type = [&](const char* words) { io.AddInputCharactersUTF8(words); frames(3); };
        const auto enter = [&]() {
            entered = false;
            press(ImGuiKey_Enter);
            frames(3);
            CHECK(entered);
            const std::string typed = field.take();
            frames(3);
            return typed;
        };

        field.focus();
        frames(3);
        type("Привет ");
        for (const char* piece : {"👩", "\u200D", "🚀", "🇺", "🇦"}) type(piece);         // as a keyboard may send them
        type(" :black_heart:");
        CHECK_IS(enter(), std::string("Привет 👩‍🚀🇺🇦 🖤"));

        type("a👍🏽🏳️‍🌈b");                               // each goes, or is stepped over, as a whole
        for (const ImGuiKey key : {ImGuiKey_Backspace, ImGuiKey_Backspace, ImGuiKey_LeftArrow}) {
            press(key);
            frames(2);
        }
        type("Ж");
        CHECK_IS(enter(), std::string("aЖ👍🏽"));

        // Pick one from the window, in the middle of a text.
        type("one two");
        for (int i = 0; i < 3; ++i) {
            press(ImGuiKey_LeftArrow);
            frames(2);
        }
        click(button, frames);
        screen.save(pictures, "picker.bmp");
        type("черное сердце");
        screen.save(pictures, "picker_russian.bmp");
        const auto window = [](const char* part) -> const ImGuiWindow* {
            for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
                if (w->WasActive && std::string(w->Name).find(part) != std::string::npos) return w;
            }
            return nullptr;
        };
        const ImGuiWindow* all = window("##Popup");
        CHECK(all && all->Pos.x >= 0 && all->Pos.x + all->Size.x <= 900 && all->Pos.y >= 0 && all->Pos.y + all->Size.y <= button.y);
        const ImGuiWindow* found = window("/found");
        CHECK(found);
        if (found) click(ImVec2(found->Pos.x + 12, found->Pos.y + 12), frames);
        press(ImGuiKey_Escape);
        frames(4);
        type("!");                                          // the cursor is behind what was picked
        CHECK_IS(enter(), std::string("one 🖤!two"));

        click(button, frames);                              // and the first one with Enter
        type("flag ukr");
        press(ImGuiKey_Enter);
        frames(4);
        type("?");
        CHECK_IS(enter(), std::string("🇺🇦?"));
        CHECK(cfg.recent_emoji.size() == 2 && cfg.recent_emoji[0] == "🇺🇦" && cfg.recent_emoji[1] == "🖤");
        ImGui_ImplSDLRenderer3_Shutdown();
    }
    ImGui::DestroyContext();
}

void test_window(RendererMode mode, const std::string& pictures, const std::string& name, float display_scale, float density) {
    const bool classic = mode == RendererMode::Classic;
    const auto settings = std::filesystem::temp_directory_path() / "openvchat-ui-test";
    std::error_code ec;
    std::filesystem::remove_all(settings, ec);
    ClientUi ui;
    ui.init(false, settings.string());
    if (density > 1.0f) ImGui::GetIO().ConfigMacOSXBehaviors = true;        // there, Cmd and Ctrl change places
    {
        const auto size = [&](int n) { return static_cast<int>(static_cast<float>(n) * display_scale * density); };
        Screen screen(size(1000), size(640), density);
        ImGui_ImplSDLRenderer3_Init(screen.renderer);
        ClientConfig cfg;
        cfg.renderer = mode;
        WorldScene scene;
        IrcSession irc;
        UiCallbacks cb;
        std::string sent, gesture;
        cb.on_send_chat = [&](const std::string& words) { sent = words; };
        cb.on_gesture = [&](const std::string& name) { gesture = name; };
        std::vector<ClientEvent> log;
        const auto say = [&](const char* who, const char* words) {
            ClientEvent ev;
            ev.seq = log.size() + 1;
            ev.kind = "said";
            ev.time_str = "12:00:00";
            ev.who = who;
            ev.text = words;
            log.push_back(ev);
        };
        say("Андрей", "Привет! Съешь ещё этих мягких французских булок, да выпей чаю.");
        say("Оксана", "Щиро вітаю, їжаче! Ґава, єнот.");
        say("Vespera", "🖤 ❤️ 😀 👩‍🚀 🇺🇦 👍🏽 🏳️‍🌈 1️⃣ ⚫ and signs ❤ © ™ ✔ → ∞");
        say("Zoë", "Ça va, garçon? Größe, Łódź, Istanbul’da çığ");
        say("Ελένη", "Καλημέρα κόσμε");
        say("さくら", "こんにちは、世界。 안녕하세요 你好");
        const std::function<void(int)> frames = [&](int n) {
            for (int i = 0; i < n; ++i) {
                screen.frame([&]() {
                    return ui.build_frame(cfg, scene, irc, "test", "", {}, log, {}, {}, false, display_scale, cb);
                });
            }
        };
        const auto missing = [&](size_t lines) {
            std::string out;
            for (size_t i = 0; i < lines; ++i) {
                for (const char32_t letter : text::letters(emoji::packed(log[i].who + log[i].text))) {
                    if (letter <= ' ') continue;
                    for (int f = classic ? 1 : 0; f < (classic ? fonts::kFaces : 1); ++f) {
                        if (fonts::face(static_cast<fonts::Face>(f))->IsGlyphInFont(static_cast<ImWchar>(letter))) continue;
                        text::append_letter(out, letter);
                        break;
                    }
                }
            }
            return out;
        };
        // Fonts are looked for a little at a time. Those for Chinese and Japanese are not on every computer.
        for (int i = 0; i < 60 && (i < 2 || !missing(log.size()).empty()); ++i) frames(5);
        CHECK_IS(missing(log.size() - 1), std::string());
        if (!missing(log.size()).empty()) std::cout << "no font here has " << missing(log.size()) << "\n";
        CHECK(screen.count(0xDD, 0x2E, 0x44) > size(10));           // the red heart
        CHECK(screen.count(0x00, 0x5B, 0xBB) + screen.count(0x00, 0x5B, 0xBF) > size(10));      // the flag's blue
        CHECK(screen.count(0xFF, 0xCC, 0x4D) > size(10));           // the yellow face
        // Clicking a button leaves the world its keys, all but those that move about in the panel. The
        // classic window has no such keys.
        const auto layout = ClassicLayout::measure(static_cast<int>(ImGui::GetIO().DisplaySize.x),
                                                   static_cast<int>(ImGui::GetIO().DisplaySize.y), display_scale);
        if (classic) {
            CHECK(std::abs(layout.scale - display_scale) < 0.01f);
            CHECK(ui.classic_viewport().w == layout.world.w && ui.classic_viewport().h == layout.world.h);
            click(ImVec2(352 * layout.scale, static_cast<float>(layout.toolbar.y) + 14 * layout.scale), frames);
        } else {
            CHECK(ui.classic_viewport().w == 0);
        }
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
            if (std::string(w->Name) == "Gestures") click(ImVec2(w->Pos.x + w->Size.x / 9, w->Pos.y + w->Size.y * 0.7f), frames);
        }
        CHECK_IS(gesture, std::string("Wave"));
        CHECK(!ui.uses_key(SDL_SCANCODE_W) && !ui.uses_key(SDL_SCANCODE_RETURN) && ui.uses_key(SDL_SCANCODE_UP) != classic);
        press(ImGuiKey_RightArrow);
        frames(3);
        CHECK(!classic || (!ui.uses_key(SDL_SCANCODE_RETURN) && !ImGui::GetIO().NavVisible));   // it only walked
        ui.focus_chat();
        frames(3);
        CHECK(ui.uses_key(SDL_SCANCODE_W) && ui.uses_key(SDL_SCANCODE_RETURN));
        const auto type = [&](const char* words) {
            ImGui::GetIO().AddInputCharactersUTF8(words);
            frames(2);
        };
        type("/me Привет, мир 🖤");             // the classic window keeps what nobody would hear, but not commands
        press(ImGuiKey_Enter);
        frames(3);
        CHECK_IS(sent, std::string("/me Привет, мир 🖤"));
        // It keeps the keyboard, for the next line.
        type("/me ещё");
        press(ImGuiKey_Enter);
        frames(3);
        CHECK_IS(sent, std::string("/me ещё"));
        if (classic) {                          // an emoji with the keyboard alone
            type("/me рад ");
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            press(ImGuiKey_Period);
            frames(2);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
            frames(4);
            type("черное сердце");
            screen.save(pictures, "picker_" + name);
            press(ImGuiKey_Enter);
            frames(5);
            type("!");
            press(ImGuiKey_Enter);
            frames(3);
            CHECK_IS(sent, std::string("/me рад 🖤!"));
            // Cut and paste, from the menu.
            type("Щука 👩‍🚀");
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, true);
            press(ImGuiKey_E);
            frames(3);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, false);
            frames(3);
            press(ImGuiKey_T);
            frames(4);
            char* clip = SDL_GetClipboardText();
            CHECK_IS(std::string(clip ? clip : ""), std::string("Щука 👩‍🚀"));
            SDL_free(clip);
            type("/me Привет, мир 🖤 и 🇺🇦");
            press(ImGuiKey_Enter);
            frames(3);
            CHECK_IS(sent, std::string("/me Привет, мир 🖤 и 🇺🇦"));
            type("И дальше 🖤");
        }
        screen.save(pictures, name);
        std::cout << name << " uses";
        for (const auto& source : ImGui::GetIO().Fonts->Sources) std::cout << " " << source.Name << ";";
        std::cout << "\n";
        ImGui_ImplSDLRenderer3_Shutdown();
    }
    ui.shutdown();
    std::filesystem::remove_all(settings, ec);
}

// Somebody without V-Chat files starts the program for the first time.
void test_first_start(const std::string& pictures) {
    const auto settings = std::filesystem::temp_directory_path() / "openvchat-ui-test";
    ClientUi ui;
    ui.init(false, settings.string());
    {
        Screen screen(1000, 640);
        ImGui_ImplSDLRenderer3_Init(screen.renderer);
        WorldScene scene;
        IrcSession irc;
        ClientConfig cfg;
        AssetSetupUiState setup;
        setup.open_on_start = true;
        setup.demo_world = "Demo/Worlds/Moon Hall";                 // a download has it beside the program
        std::string opened;
        UiCallbacks cb;
        cb.on_open_world = [&](const std::string& world) { opened = world; };
        const auto dialog = [] { return ImGui::FindWindowByName("V-Chat 2.0 Files Setup"); };
        const std::function<void(int)> frames = [&](int n) {
            for (int i = 0; i < n; ++i) {
                screen.frame([&]() { return ui.build_frame(cfg, scene, irc, "test", "", {}, {}, {}, setup, false, 1.0f, cb); });
            }
        };
        frames(5);
        CHECK(dialog() && dialog()->WasActive);
        screen.save(pictures, "first_start.bmp");
        if (dialog()) ImGui::ActivateItemByID(dialog()->GetID("Visit Moon Hall"));
        frames(5);
        CHECK_IS(opened, setup.demo_world);
        CHECK(!dialog() || !dialog()->WasActive);
        ImGui_ImplSDLRenderer3_Shutdown();
    }
    ui.shutdown();
    std::error_code ec;
    std::filesystem::remove_all(settings, ec);
}

} // namespace

int main(int argc, char** argv) {
    const std::string pictures = argc > 1 ? argv[1] : "";
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "SDL: " << SDL_GetError() << "\n";
        return 1;
    }
    test_emoji();
    test_language();
    test_wire();
    test_field_and_picker(pictures);
    for (const auto mode : {RendererMode::Modern, RendererMode::Classic}) {
        const std::string name = mode == RendererMode::Classic ? "classic" : "window";
        test_window(mode, pictures, name + ".bmp", 1.0f, 1.0f);
        test_window(mode, pictures, name + "_large.bmp", 2.5f, 1.0f);       // Windows at 250 %
        test_window(mode, pictures, name + "_dense.bmp", 1.0f, 2.0f);       // a Mac, or a browser
    }
    test_first_start(pictures);
    SDL_Quit();
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("client UI tests passed")) << "\n";
    return failures ? 1 : 0;
}
