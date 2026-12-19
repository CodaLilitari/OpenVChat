// OpenVChat SDL3 Client — Dear ImGui UI implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "ui_imgui.hpp"
#include "classic_layout.hpp"
#include "classic_art.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#  ifdef _WIN32
#    ifndef NOMINMAX
#      define NOMINMAX
#    endif
#    include <windows.h>
#  endif
#endif

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

#if defined(_WIN32) && defined(OPENVCHAT_HAS_IMGUI)
// Wine may expose a mapped typeface through GDI without a corresponding
// C:\Windows\Fonts file. Read the installed face into this atlas only.
ImFont* system_font(const char* file, const wchar_t* family, float size, int weight, bool italic) {
    auto* fonts = ImGui::GetIO().Fonts;
    if (const char* windows = std::getenv("WINDIR")) {
        const auto path = fs::path(windows) / "Fonts" / file;
        std::error_code ec;
        if (fs::is_regular_file(path, ec))
            if (auto* font = fonts->AddFontFromFileTTF(path.string().c_str(), size)) return font;
    }

    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return nullptr;
    HFONT font = CreateFontW(-13, 0, 0, 0, weight, italic, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, family);
    HGDIOBJ previous = font ? SelectObject(dc, font) : nullptr;
    ImFont* result = nullptr;
    if (previous) {
        const DWORD bytes = GetFontData(dc, 0, 0, nullptr, 0);
        if (bytes > 100 && bytes <= 16 * 1024 * 1024) {
            void* data = ImGui::MemAlloc(bytes);
            if (data && GetFontData(dc, 0, 0, data, bytes) == bytes)
                result = fonts->AddFontFromMemoryTTF(data, int(bytes), size); // atlas takes ownership
            else if (data) ImGui::MemFree(data);
        }
        SelectObject(dc, previous);
    }
    if (font) DeleteObject(font);
    DeleteDC(dc);
    return result;
}
#endif

void copy_str(char* dst, size_t cap, const std::string& src) {
    if (cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

} // namespace

ClientUi::~ClientUi() {
    shutdown();
}

void ClientUi::init(bool headless, const std::string& config_path) {
    headless_ = headless;
    if (headless_) return;
#ifdef OPENVCHAT_HAS_IMGUI
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Keep Modern panel positions alongside the profile. Tests without a
    // profile must never read or overwrite the user's saved layout.
    io.IniFilename = nullptr;
    if (!config_path.empty()) {
        auto path = fs::path(config_path).replace_extension(".layout.ini");
        std::error_code ec;
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
        if (!ec) {
            layout_file_ = path.string();
            io.IniFilename = layout_file_.c_str();
        }
    }
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Leaving a text field must hand arrows, gestures and F2 back to the world.
    io.ConfigNavCaptureKeyboard = false;
    io.Fonts->AddFontDefault();
#ifdef _WIN32
    const auto ntdll = GetModuleHandleW(L"ntdll.dll");
    compact_metrics_ = ntdll && GetProcAddress(ntdll, "wine_get_version");
    const float size = compact_metrics_ ? 14.f : 15.f;
    classic_font_ = system_font("tahoma.ttf", L"Tahoma", size, FW_NORMAL, false);
    classic_chat_font_ = system_font("arial.ttf", L"Arial", size, FW_NORMAL, false);
    classic_bold_font_ = system_font("arialbd.ttf", L"Arial", size, FW_BOLD, false);
    classic_info_font_ = system_font("ariali.ttf", L"Arial", size, FW_NORMAL, true);
#endif
    ImGui::StyleColorsDark();
    initialized_ = true;
#endif
}

void ClientUi::shutdown() {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) {
        clear_classic_art();
        ImGui::DestroyContext();
        initialized_ = false;
    }
#endif
}

bool ClientUi::wants_keyboard() const {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) return ImGui::GetIO().WantCaptureKeyboard || transcript_.focused ||
        rebinding_slot_ >= 0 || classic_dialog_active_ ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
#endif
    return false;
}

bool ClientUi::wants_mouse() const {
#ifdef OPENVCHAT_HAS_IMGUI
    // A popup opened from the keyboard may precede WantCaptureMouse by
    // one frame. Its first click must never travel through to a portal.
    if (initialized_) return ImGui::GetIO().WantCaptureMouse ||
        (classic_style_ && ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
#endif
    return false;
}

void ClientUi::resync_paths(const ClientConfig& cfg) {
    // Setup can finish extracting binaries at an unchanged path.
    clear_classic_art();
    copy_str(vchat_root_buf_, sizeof(vchat_root_buf_), cfg.vchat_root);
    copy_str(hd_pack_buf_, sizeof(hd_pack_buf_), cfg.hd_pack_dir);
}

ImDrawData* ClientUi::build_frame(ClientConfig& cfg,
                                  const WorldScene& scene,
                                  const IrcSession& irc,
                                  const char* active_renderer_name,
                                  const std::string& hovered_status,
                                  const std::vector<std::string>& discovered_worlds,
                                  const std::vector<ClientEvent>& chat_log,
                                  const std::vector<AccessibleAnnouncement>& a11y_log,
                                  const AssetSetupUiState& asset_setup,
                                  bool overview_camera,
                                  const UiCallbacks& cb) {
#ifdef OPENVCHAT_HAS_IMGUI
    if (!initialized_ || headless_) return nullptr;

    const bool classic = cfg.renderer == RendererMode::Classic;
    ImGuiIO& io = ImGui::GetIO();
    if (classic != classic_style_ || cfg.accessibility.high_contrast != applied_high_contrast_) {
        classic_style_ = classic;
        ImGui::GetStyle() = ImGuiStyle();
        io.FontDefault = classic ? classic_font_ : nullptr;
        applied_high_contrast_ = cfg.accessibility.high_contrast;
        if (applied_high_contrast_) {
            ImGui::StyleColorsDark();
            ImGuiStyle& st = ImGui::GetStyle();
            st.Colors[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.96f);
            st.Colors[ImGuiCol_Text] = ImVec4(1.0f, 1.0f, 0.90f, 1.0f);
            st.Colors[ImGuiCol_Border] = ImVec4(1.0f, 0.90f, 0.20f, 1.0f);
            st.FrameBorderSize = 1.5f;
            st.WindowBorderSize = 2.0f;
        } else if (classic) {
            ImGui::StyleColorsLight();
            auto& st = ImGui::GetStyle();
            st.Colors[ImGuiCol_WindowBg] = ImVec4(.94f,.94f,.94f,1);
            st.Colors[ImGuiCol_MenuBarBg] = ImVec4(1,1,1,1);
            st.Colors[ImGuiCol_FrameBg] = ImVec4(1,1,1,1);
            st.Colors[ImGuiCol_Button] = ImVec4(.85f,.85f,.85f,1);
            st.Colors[ImGuiCol_TitleBgActive] = ImVec4(.69f,.79f,.89f,1);
            st.FrameBorderSize = 1;
            st.ScrollbarRounding = 0;
        } else {
            ImGui::StyleColorsDark();
        }
    }
    ImGui::GetStyle().FontScaleMain = classic ?
        ClassicLayout::measure(int(io.DisplaySize.x), int(io.DisplaySize.y), cfg.accessibility.ui_scale).scale :
        std::clamp(cfg.accessibility.ui_scale, 0.8f, 2.0f);

    if (!buffers_synced_) {
        copy_str(server_buf_, sizeof(server_buf_), cfg.server);
        copy_str(nick_buf_, sizeof(nick_buf_), cfg.nick);
        copy_str(channel_buf_, sizeof(channel_buf_), cfg.channel);
        copy_str(avatar_buf_, sizeof(avatar_buf_), cfg.avatar);
        copy_str(vchat_root_buf_, sizeof(vchat_root_buf_), cfg.vchat_root);
        copy_str(hd_pack_buf_, sizeof(hd_pack_buf_), cfg.hd_pack_dir);
        buffers_synced_ = true;
    }
    if (!auto_opened_setup_ && asset_setup.open_on_start) {
        show_asset_setup_ = true;
        auto_opened_setup_ = true;
    }

    ImGui::NewFrame();

    if (classic) {
        classic_frame(cfg, scene, irc, hovered_status, chat_log, overview_camera, cb);
    } else {
    classic_dialog_active_ = false;
    transcript_.focused = false;

    // Top menu bar
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("World")) {
            if (ImGui::MenuItem("Worlds Browser...", nullptr, show_worlds_)) show_worlds_ = !show_worlds_;
            if (ImGui::MenuItem("Import / Locate V-Chat Files...", nullptr, show_asset_setup_)) {
                show_asset_setup_ = !show_asset_setup_;
                if (show_asset_setup_ && cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(overview_camera ? "Switch to Avatar Camera" : "Switch to Overview Camera", "Tab")) {
                if (cb.on_toggle_camera) cb.on_toggle_camera();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Network")) {
            if (!cb.connect_status.empty()) {
                if (ImGui::MenuItem("Cancel Connect") && cb.on_cancel_connect) cb.on_cancel_connect();
            } else if (ImGui::MenuItem("Connect / Channel...", nullptr, show_connect_)) show_connect_ = !show_connect_;
            if (irc.is_connected() && ImGui::MenuItem("Disconnect")) {
                if (cb.on_disconnect) cb.on_disconnect();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Renderer")) {
            if (ImGui::MenuItem("Classic (V-Chat palette / nearest)", "F2", cfg.renderer == RendererMode::Classic)) {
                if (cb.on_switch_renderer) cb.on_switch_renderer(RendererMode::Classic);
            }
            if (ImGui::MenuItem("Modern (SDL3 GPU / MSAA / HD packs)", "F2", cfg.renderer == RendererMode::Modern)) {
                if (cb.on_switch_renderer) cb.on_switch_renderer(RendererMode::Modern);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Settings & Controls...", nullptr, show_settings_)) show_settings_ = !show_settings_;
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::Text("World: %s | %s | %s",
                    scene.loaded() ? scene.name().c_str() : "(none)",
                    active_renderer_name ? active_renderer_name : "?",
                    !cb.connect_status.empty() ? cb.connect_status.c_str() : irc.is_joined() ? irc.channel().c_str() : (irc.is_connected() ? "connected" : "offline"));
        ImGui::EndMainMenuBar();
    }

    // Gesture bar (top-left)
    ImGui::SetNextWindowPos(ImVec2(10, 30), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.75f);
    if (ImGui::Begin("Gestures", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
        const char* names[] = {"Wave", "Happy", "Flirt", "Shrug", "Sad", "Angry", "Silly"};
        for (int i = 0; i < 7; ++i) {
            if (i > 0) ImGui::SameLine();
            if (ImGui::Button(names[i])) {
                if (cb.on_gesture) cb.on_gesture(names[i]);
            }
        }
    }
    ImGui::End();

    // Right sidebar: Members & Portals / Hotlinks
    ImGui::SetNextWindowPos(ImVec2(std::max(10.0f, io.DisplaySize.x - 290.0f), 30), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(280, 360), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Room & Portals")) {
        if (ImGui::BeginTabBar("RoomTabs")) {
            if (ImGui::BeginTabItem("Members")) {
                const auto members = irc.members();
                ImGui::Text("You: %s (%s)", irc.nick().c_str(), irc.avatar_file().c_str());
                ImGui::Separator();
                for (const auto& m : members) {
                    ImGui::PushID(m.nick.c_str());
                    if (ImGui::Selectable(m.nick.c_str(), std::string(whisper_target_) == m.nick)) {
                        copy_str(whisper_target_, sizeof(whisper_target_), m.nick);
                    }
                    if (m.ignored) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(ignored)");
                    }
                    if (m.uses_vchat) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("[%s]", m.avatar_file.empty() ? "vchat" : m.avatar_file.c_str());
                    }
                    if (!m.last_gesture.empty()) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "(%s)", m.last_gesture.c_str());
                    }
                    ImGui::PopID();
                }
                if (whisper_target_[0] != '\0') {
                    ImGui::Separator();
                    for (const auto& m : members) {
                        if (m.nick!=whisper_target_ || !cb.on_set_ignored) continue;
                        bool ignored=m.ignored;
                        if (ImGui::Checkbox("Ignore incoming messages",&ignored)) cb.on_set_ignored(m.nick,ignored);
                    }
                    ImGui::Text("Whisper to %s:", whisper_target_);
                    ImGui::SetNextItemWidth(-60.0f);
                    bool send_w = ImGui::InputText("##whisper", whisper_input_, sizeof(whisper_input_),
                                                   ImGuiInputTextFlags_EnterReturnsTrue);
                    ImGui::SameLine();
                    if (ImGui::Button("Send") || send_w) {
                        if (whisper_input_[0] != '\0' && cb.on_send_whisper) {
                            cb.on_send_whisper(whisper_target_, whisper_input_);
                            whisper_input_[0] = '\0';
                        }
                    }
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Portals & Links")) {
                const auto& links = scene.hotlinks();
                if (links.empty()) {
                    ImGui::TextDisabled("No hotlinks in this world.");
                }
                for (size_t i = 0; i < links.size(); ++i) {
                    const auto& l = links[i];
                    ImGui::PushID(static_cast<int>(i));
                    std::string label = "[" + l.kind + "] " + l.object;
                    if (!l.description.empty()) label += " - " + l.description;
                    if (ImGui::Button(label.c_str(), ImVec2(-1, 0))) {
                        if (cb.on_activate_hotlink) cb.on_activate_hotlink(static_cast<int>(i));
                    }
                    ImGui::PopID();
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();

    // Bottom chat panel + status bar
    ImGui::SetNextWindowPos(ImVec2(10, std::max(80.0f, io.DisplaySize.y - 220.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(std::min(760.0f, io.DisplaySize.x - 20.0f), 190), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Chat")) {
        ImGui::BeginChild("ChatScroll", ImVec2(0, -32), true);
        for (const auto& ev : chat_log) {
            if (ev.kind == "said") {
                ImGui::TextWrapped("[%s] <%s> %s", ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else if (ev.kind == "whisper") {
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.9f, 1.0f), "[%s] (whisper from %s) %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else if (ev.kind == "whispered") {
                ImGui::TextColored(ImVec4(0.9f, 0.7f, 1.0f, 1.0f), "[%s] (whisper to %s) %s",
                                   ev.time_str.c_str(), ev.to.c_str(), ev.text.c_str());
            } else if (ev.kind == "gesture") {
                ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.7f, 1.0f), "[%s] * %s %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.gesture.c_str());
            } else if (ev.kind == "action") {
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "[%s] * %s %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else {
                ImGui::TextDisabled("[%s] [%s] %s %s", ev.time_str.c_str(), ev.kind.c_str(),
                                    ev.who.c_str(), ev.text.empty() ? ev.channel.c_str() : ev.text.c_str());
            }
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        ImGui::SetNextItemWidth(-70.0f);
        if (focus_chat_) { ImGui::SetKeyboardFocusHere(); focus_chat_ = false; }
        const bool submitted = ImGui::InputText("##chat_input", chat_input_, sizeof(chat_input_),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Say", ImVec2(60, 0)) || submitted) {
            if (chat_input_[0] != '\0' && cb.on_send_chat) {
                cb.on_send_chat(chat_input_);
                chat_input_[0] = '\0';
            }
        }
    }
    ImGui::End();

    // Status bar (bottom strip) for hovered hotlinks/portals
    if (!hovered_status.empty()) {
        ImGui::SetNextWindowPos(ImVec2(10, io.DisplaySize.y - 28));
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("##Status", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::Text("%s", hovered_status.c_str());
        ImGui::End();
    }

    } // Modern overlay

    // Optional Worlds Browser
    if (show_worlds_) {
        if (classic) classic_dialog_size(320,400);
        else ImGui::SetNextWindowSize(ImVec2(320, 400), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Worlds Browser", &show_worlds_)) {
            classic_dialog_focus(show_worlds_);
            if (discovered_worlds.empty()) {
                ImGui::TextWrapped("No worlds found. Import or locate your V-Chat 2.0 files first.");
                if (ImGui::Button("Import / Locate V-Chat Files...")) {
                    show_asset_setup_ = true;
                    if (cb.on_rescan_vchat) cb.on_rescan_vchat();
                }
            }
            for (const auto& wp : discovered_worlds) {
                const std::string wname = fs::path(wp).filename().string();
                ImGui::PushID(wp.c_str());
                if (ImGui::Button(wname.c_str(), ImVec2(-1, 0))) {
                    if (cb.on_open_world) cb.on_open_world(wp);
                    show_worlds_ = false;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

    // Keep the form fields for retry. Never submit two simultaneous logins.
    if (show_connect_ && !cb.connect_status.empty()) show_connect_ = false;
    if (show_connect_) {
        if (classic) classic_dialog_size(400,280);
        else ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x-10, 400*ImGui::GetStyle().FontScaleMain),
                                            std::min(io.DisplaySize.y-40, 280*ImGui::GetStyle().FontScaleMain)), ImGuiCond_Appearing);
        if (ImGui::Begin("Connect to IRC", &show_connect_)) {
            classic_dialog_focus(show_connect_);
            if (classic && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputText("Server", server_buf_, sizeof(server_buf_));
            ImGui::InputInt("Port", &cfg.port);
#if !defined(OPENVCHAT_HAS_OPENSSL) && !defined(__EMSCRIPTEN__)
            if (!cfg.tls) ImGui::TextDisabled("TLS unavailable in this build");
            else if (ImGui::Checkbox("TLS unavailable (uncheck for plain IRC)", &cfg.tls)) {
                if (cfg.port == 6697) cfg.port = 6667;
            }
#else
            if (ImGui::Checkbox("TLS (port 6697)", &cfg.tls)) {
                if (cfg.tls && cfg.port == 6667) cfg.port = 6697;
                if (!cfg.tls && cfg.port == 6697) cfg.port = 6667;
            }
#endif
            ImGui::InputText("Nick", nick_buf_, sizeof(nick_buf_));
            ImGui::InputText("Channel", channel_buf_, sizeof(channel_buf_));
            ImGui::InputText("Avatar", avatar_buf_, sizeof(avatar_buf_));
            ImGui::Checkbox("UTF-8 chat (disable for pure CP1252)", &cfg.utf8_chat);
            const bool valid = server_buf_[0] && nick_buf_[0] && cfg.port > 0 && cfg.port <= 65535;
            ImGui::BeginDisabled(!valid);
            if (ImGui::Button("Connect & Join")) {
                cfg.server = server_buf_;
                cfg.nick = nick_buf_;
                cfg.channel = channel_buf_;
                cfg.avatar = avatar_buf_;
                if (cb.on_connect) cb.on_connect();
#ifdef __EMSCRIPTEN__
                if (irc.is_joined()) show_connect_ = false;
#else
                show_connect_ = false;
#endif
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (irc.is_connected() && ImGui::Button("Join Channel")) {
                cfg.channel = channel_buf_;
                if (cb.on_join_channel) cb.on_join_channel(cfg.channel);
            }
        }
        ImGui::End();
    }

    // Optional Settings & Rebindable Controls dialog
    if (show_settings_) {
        if (classic) classic_dialog_size(500,460);
        else ImGui::SetNextWindowSize(ImVec2(500, 460), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Settings & Rebindable Controls", &show_settings_)) {
            classic_dialog_focus(show_settings_);
            // Leave room for the field label as well as the Browse button.
            const auto& style = ImGui::GetStyle();
            const float path_room = classic ?
                ImGui::CalcTextSize("HD Pack Folder").x + ImGui::CalcTextSize("Browse...").x +
                style.ItemInnerSpacing.x + style.ItemSpacing.x + 2 * style.FramePadding.x + 2 : 95.f;
            ImGui::SetNextItemWidth(-path_room);
            ImGui::InputText("V-Chat Folder", vchat_root_buf_, sizeof(vchat_root_buf_));
            ImGui::SameLine();
            if (ImGui::Button("Browse...##vchat") && cb.on_browse_vchat_folder) {
                cb.on_browse_vchat_folder();
            }
            ImGui::SetNextItemWidth(-path_room);
            ImGui::InputText("HD Pack Folder", hd_pack_buf_, sizeof(hd_pack_buf_));
            ImGui::SameLine();
            if (ImGui::Button("Browse...##hdpack") && cb.on_browse_hd_pack_folder) {
                cb.on_browse_hd_pack_folder();
            }
            if (ImGui::Button("Apply & Save Folders")) {
                cfg.vchat_root = vchat_root_buf_;
                cfg.hd_pack_dir = hd_pack_buf_;
                if (cb.on_options_changed) cb.on_options_changed();
            }
            ImGui::SameLine();
            if (ImGui::Button("V-Chat Files Setup Wizard...")) {
                show_asset_setup_ = true;
                if (cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::Separator();
            if (ImGui::Checkbox("Classic: world.pal quantization", &cfg.classic_palette)) {
                if (cb.on_options_changed) cb.on_options_changed();
            }
            const char* msaa_items[] = {"Off (1x)", "2x MSAA", "4x MSAA"};
            int msaa_idx = (cfg.msaa_samples >= 4) ? 2 : (cfg.msaa_samples >= 2 ? 1 : 0);
            if (ImGui::Combo("Modern: MSAA", &msaa_idx, msaa_items, 3)) {
                cfg.msaa_samples = (msaa_idx == 2) ? 4 : (msaa_idx == 1 ? 2 : 1);
                if (cb.on_options_changed) cb.on_options_changed();
            }
            bool audio_changed = ImGui::SliderFloat("Audio Volume", &cfg.master_volume, 0.0f, 1.0f);
            audio_changed |= ImGui::Checkbox("Mute Audio", &cfg.muted);
            if (audio_changed) {
                if (cb.on_options_changed) cb.on_options_changed();
            }

            ImGui::Separator();
            ImGui::Text("Accessibility (%s):", AccessibilityManager::tts_backend_name());
            bool changed = ImGui::Checkbox("Text-to-Speech (TTS)", &cfg.accessibility.tts_enabled);
            changed |= ImGui::Checkbox("Announce gestures in text/TTS", &cfg.accessibility.announce_gestures);
            changed |= ImGui::Checkbox("Announce arrivals/departures", &cfg.accessibility.announce_arrivals);
            changed |= ImGui::Checkbox("High-contrast UI theme", &cfg.accessibility.high_contrast);
            changed |= ImGui::SliderFloat("UI Scale", &cfg.accessibility.ui_scale, 0.9f, 2.0f, "%.2fx");
            if (changed) {
                if (cb.on_options_changed) cb.on_options_changed();
            }
            ImGui::Checkbox("Show Accessible Transcript Window", &show_a11y_log_);

            ImGui::Separator();
            ImGui::Text("Key Bindings (click to rebind):");
            struct BindRow { const char* label; SDL_Scancode* key; };
            BindRow rows[] = {
                {"Move Forward", &cfg.keys.move_forward},
                {"Move Backward", &cfg.keys.move_backward},
                {"Turn Left", &cfg.keys.turn_left},
                {"Turn Right", &cfg.keys.turn_right},
                {"Strafe Left", &cfg.keys.strafe_left},
                {"Strafe Right", &cfg.keys.strafe_right},
                {"Fly Up", &cfg.keys.move_up},
                {"Fly Down", &cfg.keys.move_down},
                {"Toggle Camera", &cfg.keys.toggle_camera},
                {"Toggle Renderer", &cfg.keys.toggle_renderer},
            };
            if (rebinding_slot_ >= 0) {
                int num_keys = 0;
                const bool* kstate = SDL_GetKeyboardState(&num_keys);
                for (int sc = 4; sc < num_keys; ++sc) {
                    if (kstate[sc]) {
                        *rows[rebinding_slot_].key = static_cast<SDL_Scancode>(sc);
                        rebinding_slot_ = -1;
                        break;
                    }
                }
            }
            for (int i = 0; i < static_cast<int>(sizeof(rows) / sizeof(rows[0])); ++i) {
                ImGui::PushID(i);
                const char* kname = (rebinding_slot_ == i) ? "<Press key...>" : SDL_GetScancodeName(*rows[i].key);
                ImGui::Text("%-16s", rows[i].label);
                ImGui::SameLine(180);
                if (ImGui::Button(kname, ImVec2(140, 0))) {
                    rebinding_slot_ = i;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
        if (!show_settings_) rebinding_slot_ = -1;
    }

    // V-Chat 2.0 Files Setup Wizard (shared with vchatfmt, MCP tools, and Blender add-on)
    if (show_asset_setup_) {
        ImGui::SetNextWindowSize(ImVec2(std::min(760.f,io.DisplaySize.x-16),
                                       std::min(520.f,io.DisplaySize.y-50)), ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x*.5f, io.DisplaySize.y*.5f), ImGuiCond_Appearing, ImVec2(.5f,.5f));
        if (ImGui::Begin("V-Chat 2.0 Files Setup", &show_asset_setup_)) {
            classic_dialog_focus(show_asset_setup_);
            ImGui::TextWrapped(
                "OpenVChat ships none of Microsoft's files. Point OpenVChat at your existing "
                "Microsoft V-Chat 2.0 installation or import a downloaded archive (.zip / .exe / .cab). "
                "The saved folder is shared automatically with openvchat-client, vchatfmt, the MCP "
                "agent server, and the Blender world add-on.");
            ImGui::Separator();

            ImGui::Text("1. Download Original V-Chat 2.0 Files (opens in your web browser):");
            if (ImGui::Button("MS V-Chat Museum (Suite)")) {
                if (cb.on_open_url) cb.on_open_url("https://msvchat.github.io/");
            }
            ImGui::SameLine();
            if (ImGui::Button("archive.org (2.0.0.220 vchat2L.exe)")) {
                if (cb.on_open_url) cb.on_open_url("https://archive.org/details/2.0.0.220-vchat-2-l");
            }
            if (ImGui::GetContentRegionAvail().x >= 675) ImGui::SameLine();
            if (ImGui::Button("archive.org (Worlds ZIP)")) {
                if (cb.on_open_url) cb.on_open_url("https://archive.org/details/vchatreleasesworlds");
            }

            ImGui::Separator();
            ImGui::Text("2. Locate or Import Into OpenVChat:");
            if (asset_setup.busy) {
                ImGui::BeginDisabled();
            }
            if (ImGui::Button("Auto-Detect Installed V-Chat")) {
                if (cb.on_autodetect_vchat) cb.on_autodetect_vchat();
            }
            ImGui::SameLine();
            if (ImGui::Button("Browse V-Chat Folder...")) {
                if (cb.on_browse_vchat_folder) cb.on_browse_vchat_folder();
            }
            if (ImGui::GetContentRegionAvail().x >= 620) ImGui::SameLine();
            if (ImGui::Button("Import archive...")) {
                if (cb.on_import_vchat_archive) cb.on_import_vchat_archive();
            }
            if (asset_setup.busy) {
                ImGui::EndDisabled();
                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "Importing archive... please wait.");
            }

            if (!asset_setup.status_message.empty()) {
                ImGui::TextWrapped("%s", asset_setup.status_message.c_str());
            }
            if (asset_setup.needs_inno_launcher && !asset_setup.installer_to_launch.empty()) {
                if (ImGui::Button("Run Downloaded Installer Normally")) {
                    if (cb.on_launch_inno_installer) cb.on_launch_inno_installer(asset_setup.installer_to_launch);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(Then click Auto-Detect Installed V-Chat)");
            }

            ImGui::Separator();
            const auto& inv = asset_setup.inventory;
            ImGui::Text("Active Folder: %s", cfg.vchat_root.empty() ? "(not set)" : cfg.vchat_root.c_str());
            ImGui::Text("Worlds: %d  |  Avatars: %d  |  GIF Textures: %d  |  WAV Sounds: %d  |  Verified Binaries: %d/8",
                        inv.world_count, inv.avatar_count, inv.texture_count, inv.sound_count, inv.verified_binaries);

            if (ImGui::BeginTable("BinariesTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Binary", ImGuiTableColumnFlags_WidthFixed, 115.0f);
                ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 85.0f);
                ImGui::TableSetupColumn("Verified Build / Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& b : inv.binaries) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(b.name.c_str());
                    ImGui::TableSetColumnIndex(1);
                    if (b.status == "verified") {
                        ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "VERIFIED");
                    } else if (b.status == "unknown") {
                        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.30f, 1.0f), "UNKNOWN");
                    } else {
                        ImGui::TextDisabled("missing");
                    }
                    ImGui::TableSetColumnIndex(2);
                    if (b.status == "verified") {
                        ImGui::TextUnformatted(b.verified_label.c_str());
                    } else if (b.status == "unknown") {
                        ImGui::Text("%s...", b.sha256.substr(0, 16).c_str());
                    } else {
                        ImGui::TextDisabled("-");
                    }
                }
                ImGui::EndTable();
            }
            if (ImGui::Button("Re-Scan")) {
                if (cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Shared config: %s",
                                (cfg.config_path.empty() ? default_config_path() : cfg.config_path).c_str());
        }
        ImGui::End();
    }

    if (show_a11y_log_) {
        if (classic) classic_dialog_size(420,260);
        else ImGui::SetNextWindowSize(ImVec2(420, 260), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Accessible Transcript", &show_a11y_log_)) {
            classic_dialog_focus(show_a11y_log_);
            for (const auto& a : a11y_log) {
                ImGui::TextWrapped("[%s] %s", a.category.c_str(), a.text.c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::End();
    }

    ImGui::Render();
    return ImGui::GetDrawData();
#else
    (void)cfg; (void)scene; (void)irc; (void)active_renderer_name; (void)hovered_status;
    (void)discovered_worlds; (void)chat_log; (void)a11y_log; (void)asset_setup;
    (void)overview_camera; (void)cb;
    return nullptr;
#endif
}

} // namespace openvchat
