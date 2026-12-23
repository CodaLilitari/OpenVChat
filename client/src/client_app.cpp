// OpenVChat SDL3 Client — Core application controller implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "client_app.hpp"

#include "renderer_classic.hpp"
#include "text.hpp"
#include "vchat/avatar.hpp"
#include "vchat/chatproto.hpp"
#include "vchat/letters.hpp"
#include "web_text.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#  include <imgui_impl_sdl3.h>
#endif

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#endif

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>

namespace openvchat {

namespace {

using text::json_escape;
using Clock = std::chrono::steady_clock;

constexpr float kPi = 3.14159265358979323846f;
constexpr auto kTravelTime = std::chrono::seconds(10);

bool same(const std::string& a, const std::string& b) {
    return vchat::letters::lower(a) == vchat::letters::lower(b);
}

void refuse(AgentReply& reply, int status, const std::string& problem) {
    reply.status = status;
    reply.json = "{\"error\":\"" + json_escape(problem) + "\"}";
}

// "\\\\computer\\share": opening one of these tells that computer who is asking.
bool is_network_path(const std::string& path) {
    return path.size() > 1 && (path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/');
}

// "#V-ChatLobby" shows the world "Lobby" unless its topic says otherwise.
std::string world_of_channel(const std::string& channel) {
    std::string name = channel.substr(std::min(channel.find_first_not_of("#&%+"), channel.size()));
    const std::string low = vchat::ascii_lower(name);
    if (low.rfind("v-chat", 0) == 0) name.erase(0, 6);
    else if (low.rfind("vchat", 0) == 0) name.erase(0, 5);
    return name;
}

std::string format_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return std::string(buf);
}

// Compute which avatar frame (0..19) a remote member should show right now:
// active gesture timeline if playing, else Back (1) if facing away from viewer, else Front (0).
int resolve_member_frame(const RemoteMember& m, const RenderCamera& cam) {
    if (m.gesture_active && !m.active_gesture_name.empty()) {
        if (const auto* g = vchat::avatar::find_gesture(m.active_gesture_name)) {
            const auto ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - m.gesture_started).count());
            if (ms < g->length_ms()) {
                return g->frame_at(ms);
            }
        }
    }
    if (m.place.has_value()) {
        // V-Chat heading: direction = (cos(a), 0, sin(a)) where a = heading * 2pi / 256
        const float a = static_cast<float>(m.place->heading) * (2.0f * kPi / 256.0f);
        const float fx = std::cos(a);
        const float fz = std::sin(a);
        const float to_cam_x = cam.x - m.place->x;
        const float to_cam_z = cam.z - m.place->z;
        // If dot(facing, to_camera) < -0.25, viewer is behind this avatar -> show Back frame (1)
        const float len = std::sqrt(to_cam_x * to_cam_x + to_cam_z * to_cam_z);
        if (len > 1e-4f && ((fx * to_cam_x + fz * to_cam_z) / len) < -0.25f) {
            return vchat::avatar::BACK;
        }
    }
    return vchat::avatar::FRONT;
}

} // namespace

ClientApp::~ClientApp() {
    shutdown();
}

bool ClientApp::create_window_for_mode(RendererMode mode, std::string* err_out) {
    if (cfg_.headless) return true;
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
    (void)mode;
    window_ = SDL_CreateWindow("OpenVChat (64-bit SDL3)", cfg_.width, cfg_.height, flags);
    if (!window_) {
        if (err_out) *err_out = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
        return false;
    }
    // The usual size is meant for an ordinary screen; on one with small pixels the window needs more of them.
    SDL_Rect room{};
    if (const float larger = display_scale(); larger > 1.05f && !cfg_.exact_size &&
            SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window_), &room)) {
        SDL_SetWindowSize(window_, std::min(static_cast<int>(static_cast<float>(cfg_.width) * larger), room.w * 9 / 10),
                          std::min(static_cast<int>(static_cast<float>(cfg_.height) * larger), room.h * 9 / 10));
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    SDL_SetWindowMinimumSize(window_, 540, 360);            // less has no room for the classic window's parts
    SDL_ShowWindow(window_);
    SDL_SyncWindow(window_);
    return true;
}

float ClientApp::display_scale() const {
    // Windows measures a window in pixels, a Mac in points of two; what remains is what the user set.
    const float density = window_ ? SDL_GetWindowPixelDensity(window_) : 0.0f;
    const float scale = density > 0.0f ? SDL_GetWindowDisplayScale(window_) / density : 0.0f;
    return scale > 0.0f ? scale : 1.0f;
}

void ClientApp::destroy_window() {
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

void ClientApp::open_gamepad_if_available() {
    if (cfg_.headless || gamepad_) return;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids) {
        if (count > 0) {
            gamepad_ = SDL_OpenGamepad(ids[0]);
        }
        SDL_free(ids);
    }
}

void ClientApp::refresh_world_list() {
    discovered_worlds_.clear();
    if (!cfg_.vchat_root.empty()) {
        discovered_worlds_ = vchat::worldfolder::find_worlds(cfg_.vchat_root);
    }
}

void ClientApp::refresh_asset_inventory() {
    asset_setup_.inventory = scan_vchat_assets(cfg_.vchat_root, cfg_.vchat_binaries_dir);
    asset_setup_.open_on_start = (!cfg_.headless && cfg_.vchat_root.empty() && !scene_.loaded());
    // The downloads bring a room of our own, for people who have no V-Chat files yet.
    const char* here = SDL_GetBasePath();
    const auto room = std::filesystem::path(here ? here : "") / "Demo" / "Worlds" / "Moon Hall";
    std::error_code ec;
    asset_setup_.demo_world = here && std::filesystem::is_directory(room, ec) ? room.string() : std::string();
}

void ClientApp::persist_config_if_interactive() {
    if (cfg_.headless) return;
    const std::string target = cfg_.config_path.empty() ? default_config_path() : cfg_.config_path;
    cfg_.config_path = target;
    (void)cfg_.save_ini(target);
}

void ClientApp::begin_asset_import(const std::string& source_path) {
    if (import_running_.load()) return;
    if (import_thread_.joinable()) import_thread_.join();
    asset_setup_.busy = true;
    asset_setup_.needs_inno_launcher = false;
    asset_setup_.installer_to_launch.clear();
    asset_setup_.status_message = "Importing " + source_path + "...";
    const std::string dest = default_vchat_files_dir();
#ifdef __EMSCRIPTEN__
    import_outcome_ = import_vchat_source(source_path, dest);       // there are no threads there
    import_finished_ = true;
#else
    import_running_.store(true);
    import_thread_ = std::thread([this, source_path, dest]() {
        AssetImportOutcome outcome = import_vchat_source(source_path, dest);
        {
            std::lock_guard<std::mutex> lk(import_mu_);
            import_outcome_ = std::move(outcome);
            import_finished_ = true;
        }
        import_running_.store(false);
    });
#endif
}

void ClientApp::use_folder(const std::string& path) {
    std::lock_guard<std::mutex> lk(dialog_mu_);
    pending_dialog_kind_ = 1;
    pending_dialog_path_ = path;
}

void ClientApp::open_folder_dialog(int kind) {
#ifndef __EMSCRIPTEN__
    struct DialogCtx { ClientApp* app; int kind; };
    auto* ctx = new DialogCtx{this, kind};
    const char* default_loc = (kind == 2) ? (cfg_.hd_pack_dir.empty() ? nullptr : cfg_.hd_pack_dir.c_str())
                                          : (cfg_.vchat_root.empty() ? nullptr : cfg_.vchat_root.c_str());
    SDL_ShowOpenFolderDialog(
        [](void* userdata, const char* const* filelist, int /*filter*/) {
            std::unique_ptr<DialogCtx> c(static_cast<DialogCtx*>(userdata));
            if (filelist && filelist[0] && filelist[0][0] != '\0') {
                std::lock_guard<std::mutex> lk(c->app->dialog_mu_);
                c->app->pending_dialog_kind_ = c->kind;
                c->app->pending_dialog_path_ = filelist[0];
            }
        },
        ctx, window_, default_loc, false);
#else
    (void)kind;
#endif
}

void ClientApp::open_archive_dialog() {
#ifndef __EMSCRIPTEN__
    static const SDL_DialogFileFilter kFilters[] = {
        {"V-Chat installers & archives", "zip;exe;cab"},
        {"ZIP archives", "zip"},
        {"Windows installers", "exe"},
        {"Microsoft CAB archives", "cab"},
        {"All files", "*"},
    };
    struct DialogCtx { ClientApp* app; };
    auto* ctx = new DialogCtx{this};
    SDL_ShowOpenFileDialog(
        [](void* userdata, const char* const* filelist, int /*filter*/) {
            std::unique_ptr<DialogCtx> c(static_cast<DialogCtx*>(userdata));
            if (filelist && filelist[0] && filelist[0][0] != '\0') {
                std::lock_guard<std::mutex> lk(c->app->dialog_mu_);
                c->app->pending_dialog_kind_ = 3;
                c->app->pending_dialog_path_ = filelist[0];
            }
        },
        ctx, window_, kFilters, static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0])), nullptr, false);
#endif
}

void ClientApp::poll_pending_dialogs_and_imports() {
    int dkind = 0;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(dialog_mu_);
        if (pending_dialog_kind_ != 0) {
            dkind = pending_dialog_kind_;
            dpath = std::move(pending_dialog_path_);
            pending_dialog_kind_ = 0;
            pending_dialog_path_.clear();
        }
    }
    if (dkind == 1 && !dpath.empty()) {
        begin_asset_import(dpath);
    } else if (dkind == 2 && !dpath.empty()) {
        cfg_.hd_pack_dir = dpath;
        ui_.resync_paths(cfg_);
        persist_config_if_interactive();
    } else if (dkind == 3 && !dpath.empty()) {
        begin_asset_import(dpath);
    }

    bool done = false;
    AssetImportOutcome outcome;
    {
        std::lock_guard<std::mutex> lk(import_mu_);
        if (import_finished_) {
            outcome = std::move(import_outcome_);
            import_finished_ = false;
            done = true;
        }
    }
    if (done) {
        if (import_thread_.joinable()) import_thread_.join();
        asset_setup_.busy = false;
        asset_setup_.needs_inno_launcher = outcome.needs_inno_launcher;
        asset_setup_.installer_to_launch = outcome.installer_to_launch;
        asset_setup_.status_message = outcome.message;
        if (outcome.ok) {
            cfg_.vchat_root = outcome.vchat_root;
            cfg_.vchat_binaries_dir = outcome.binaries_dir;
            asset_setup_.inventory = outcome.inventory;
            asset_setup_.open_on_start = false;
            ui_.resync_paths(cfg_);
            persist_config_if_interactive();
            refresh_world_list();
            if (!scene_.loaded()) {
                if (auto lobby = vchat::worldfolder::find_world_by_name(cfg_.vchat_root, "Lobby")) {
                    (void)load_world(*lobby);
                } else if (!discovered_worlds_.empty()) {
                    (void)load_world(discovered_worlds_.front());
                }
            }
        }
    }
}

bool ClientApp::init(const ClientConfig& cfg, std::string* err_out) {
    cfg_ = cfg;
    scene_.set_avatar_profile(cfg_.config_path);
    quit_requested_ = false;
    elapsed_ = 0.0f;

    SDL_InitFlags flags = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD;
    if (cfg_.headless) {
        // Headless still initializes VIDEO so SDL3 GPU Vulkan/Metal works if available.
        flags = SDL_INIT_VIDEO;
    }
    if (!SDL_Init(flags)) {
        if (!cfg_.headless) {
            if (err_out) *err_out = std::string("SDL_Init failed: ") + SDL_GetError();
            return false;
        }
        // In CI without any display server, retry with dummy video driver so software paths run.
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            if (err_out) *err_out = std::string("SDL_Init(dummy) failed: ") + SDL_GetError();
            return false;
        }
    }
    sdl_inited_ = true;

    if (!create_window_for_mode(cfg_.renderer, err_out)) {
        return false;
    }

    const std::filesystem::path settings(cfg_.config_path.empty() ? default_config_path() : cfg_.config_path);
    ui_.init(cfg_.headless, settings.parent_path().string());

    if (!switch_renderer(cfg_.renderer, err_out)) {
        return false;
    }

    audio_.init(cfg_.headless);
    audio_.set_volume(cfg_.master_volume);
    audio_.set_muted(cfg_.muted);
    a11y_.init(cfg_.accessibility, cfg_.headless);
    open_gamepad_if_available();
    refresh_world_list();
    if (!cfg_.headless) {
        refresh_asset_inventory();
    }

    // Wire channel topic -> world load request (handled safely on main thread).
    irc_.on_topic_world = [this](const std::string& wname) {
        std::lock_guard<std::mutex> lk(topic_mu_);
        pending_topic_world_ = wname;
    };

    // Load initial world if specified (or Lobby from vchat_root).
    if (!cfg_.initial_world.empty()) {
        std::string werr;
        if (!load_world(cfg_.initial_world, &werr)) {
            if (err_out) *err_out = werr;
            return false;
        }
    } else if (!cfg_.vchat_root.empty()) {
        if (auto lobby = vchat::worldfolder::find_world_by_name(cfg_.vchat_root, "Lobby")) {
            (void)load_world(*lobby);
        } else if (!discovered_worlds_.empty()) {
            (void)load_world(discovered_worlds_.front());
        }
    }

    // Start Lane C loopback agent bridge if requested.
    if (cfg_.agent_port > 0) {
        if (!agent_bridge_.start(cfg_.agent_port, cfg_.agent_token)) {
            if (err_out) *err_out = "failed to bind agent bridge on 127.0.0.1:" + std::to_string(cfg_.agent_port);
            return false;
        }
    }

    // Auto-connect to IRC server if provided via CLI.
    if (!cfg_.server.empty()) {
        if (cfg_.headless && !cfg_.screenshot_path.empty()) {
            // The one frame that is drawn should show who is there.
            IrcSession::ConnectParams cp = connect_params();
            cp.channel.clear();
            if (irc_.connect(cp) && !cfg_.channel.empty()) (void)irc_.join(cfg_.channel);
        } else {
            (void)irc_.start_connect(connect_params());
        }
    }

    return true;
}

IrcSession::ConnectParams ClientApp::connect_params() const {
    IrcSession::ConnectParams cp;
    cp.server = cfg_.server;
    cp.port = cfg_.port;
    cp.tls = cfg_.tls;
    cp.tls_pin = cfg_.pinned_certificate(cfg_.server, cfg_.port);
    cp.password = cfg_.server_password;
    cp.nick = cfg_.nick;
    cp.avatar = cfg_.avatar;
    cp.channel = cfg_.channel;
    cp.worlds_root = cfg_.vchat_root;
    cp.utf8_chat = cfg_.utf8_chat;
    cp.code_page = cfg_.code_page;
    return cp;
}

void ClientApp::connect_from_settings() {
    persist_config_if_interactive();
    (void)irc_.start_connect(connect_params());
}

void ClientApp::shutdown() {
    if (import_thread_.joinable()) {
        import_thread_.join();
    }
    agent_bridge_.stop();
    irc_.disconnect();
    a11y_.shutdown();
    audio_.shutdown();
    if (renderer_) {
        renderer_->shutdown();
        renderer_.reset();
    }
    ui_.shutdown();
    if (gamepad_) {
        SDL_CloseGamepad(gamepad_);
        gamepad_ = nullptr;
    }
    destroy_window();
    if (sdl_inited_) {
        SDL_Quit();
        sdl_inited_ = false;
    }
}

bool ClientApp::switch_renderer(RendererMode mode, std::string* err_out) {
    if (renderer_) {
        renderer_->shutdown();
        renderer_.reset();
    }
    cfg_.renderer = mode;
    renderer_ = (mode == RendererMode::Classic) ? create_classic_renderer() : create_modern_renderer();

    int w = cfg_.width;
    int h = cfg_.height;
    if (window_) {
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w <= 0 || h <= 0) { w = cfg_.width; h = cfg_.height; }
    }
    RenderOptions ropts;
    ropts.classic_palette = cfg_.classic_palette;
    ropts.msaa_samples = cfg_.msaa_samples;
    return renderer_->init(window_, w, h, cfg_.headless, ropts, err_out);
}

bool ClientApp::load_world(const std::string& world_path_or_name, std::string* err_out) {
    if (!scene_.load(world_path_or_name, cfg_.vchat_root, cfg_.hd_pack_dir, err_out)) {
        return false;
    }
    // Two worlds may have different pictures for avatars of the same name.
    if (renderer_ && renderer_->mode() == RendererMode::Classic) {
        static_cast<ClassicRenderer*>(renderer_.get())->reset_portrait();
    }
    stand_at_entry();
    if (auto ov = scene_.folder()->viewpoint("camera1")) {
        overview_cam_.x = static_cast<float>(ov->x);
        overview_cam_.y = static_cast<float>(ov->y);
        overview_cam_.z = static_cast<float>(ov->z);
        overview_cam_.yaw = static_cast<float>(ov->bearing * kPi / 180.0);
        overview_cam_.pitch = -0.15f;
    } else {
        overview_cam_ = avatar_cam_;
        overview_cam_.y += 5.0f;
        overview_cam_.pitch = -0.35f;
    }

    if (scene_.folder()) {
        audio_.load_world_sounds(*scene_.folder(), cfg_.vchat_root);
        irc_.set_avatar(cfg_.avatar, scene_.folder()->folder());
    }
    size_t portal_count = 0;
    for (const auto& l : scene_.hotlinks()) {
        if (l.kind == vchat::hotlinks::kPortal) ++portal_count;
    }
    a11y_.announce_world(scene_.name(), portal_count);
    tell_place();
    return true;
}

void ClientApp::stand_at_entry() {
    hovered_hotlink_ = -1;                      // what was under the mouse is somewhere else now
    hovered_status_.clear();
    const auto ep = scene_.folder()->entry_viewpoint();
    avatar_cam_.x = static_cast<float>(ep.x);
    avatar_cam_.y = static_cast<float>(ep.y);
    avatar_cam_.z = static_cast<float>(ep.z);
    avatar_cam_.yaw = static_cast<float>(ep.bearing * kPi / 180.0);
    avatar_cam_.pitch = 0.0f;
}

void ClientApp::go_to_entry() {
    if (!scene_.loaded()) return;
    overview_mode_ = false;
    stand_at_entry();
    tell_place();
}

void ClientApp::walk_up_to(const RemoteMember& member) {
    if (!scene_.loaded() || !member.place) return;
    const double dx = double{member.place->x} - avatar_cam_.x, dz = double{member.place->z} - avatar_cam_.z;
    const double distance = std::hypot(dx, dz);
    if (!std::isfinite(distance)) return;
    overview_mode_ = false;
    constexpr double kBeside = 1.5;             // near enough to talk, and to see all of them
    if (distance > kBeside) {
        const auto there = scene_.folder()->clip_move(avatar_cam_.x, avatar_cam_.z,
                                                      member.place->x - kBeside * dx / distance,
                                                      member.place->z - kBeside * dz / distance);
        avatar_cam_.x = static_cast<float>(there.x);
        avatar_cam_.z = static_cast<float>(there.z);
    }
    if (distance > 0.001) avatar_cam_.yaw = static_cast<float>(std::atan2(dx, dz));
    avatar_cam_.pitch = 0.0f;
    hovered_hotlink_ = -1;
    hovered_status_.clear();
    tell_place();
}

void ClientApp::tell_place() {
    irc_.update_place({avatar_cam_.x, avatar_cam_.y, avatar_cam_.z,
                       vchat::chatproto::heading_from_bearing(avatar_cam_.yaw * 180.0 / kPi)}, true);
}

void ClientApp::set_avatar(const std::string& avatar_file) {
    cfg_.avatar = avatar_file;
    irc_.set_avatar(avatar_file, scene_.folder() ? scene_.folder()->folder() : "");
    persist_config_if_interactive();
}

bool ClientApp::load_world_named(const std::string& world_name, std::string* err_out) {
    const bool plain = !world_name.empty() && world_name.find_first_of("/\\:") == std::string::npos &&
                       world_name != "." && world_name != "..";
    const auto found = plain && !cfg_.vchat_root.empty()
        ? vchat::worldfolder::find_world_by_name(cfg_.vchat_root, world_name) : std::nullopt;
    if (!found) {
        if (err_out) *err_out = "there is no world called " + world_name + " in your V-Chat folder";
        return false;
    }
    return load_world(*found, err_out);
}

RenderCamera ClientApp::active_camera() const {
    RenderCamera cam = overview_mode_ ? overview_cam_ : avatar_cam_;
    // The original enlarges the scene with its pane's width; more height only shows more above and below.
    // Drawing and picking both want the angle from top to bottom.
    const Pane view = ui_.classic_viewport();
    if (view.w > 0 && view.h > 0) {
        cam.fov_deg = std::atan2(static_cast<float>(view.h), 2.0f * static_cast<float>(view.w)) * (360.0f / kPi);
    }
    return cam;
}

void ClientApp::gesture(const std::string& name) {
    ui_.preview_gesture(name);
    // On a channel an event follows, and is announced like everyone else's.
    if (!irc_.send_gesture(name)) a11y_.announce_gesture(cfg_.nick, name);
}

void ClientApp::handle_chat_command(const std::string& input) {
    if (input.empty()) return;
    if (input.rfind("/me ", 0) == 0) {
        const std::string act = input.substr(4);
        if (vchat::chatproto::gesture_action(act).has_value()) {
            irc_.send_gesture(act);
        } else {
            irc_.send_action(act);
        }
    } else if (input.rfind("/w ", 0) == 0 || input.rfind("/msg ", 0) == 0) {
        const size_t sp1 = input.find(' ');
        const size_t sp2 = input.find(' ', sp1 + 1);
        if (sp2 == std::string::npos ||
            !irc_.whisper(input.substr(sp1 + 1, sp2 - sp1 - 1), input.substr(sp2 + 1))) {
            irc_.note("refused", "To whisper, connect and then write /w name words");
        }
    } else if (input.rfind("/join ", 0) == 0) {
        std::string problem;
        if (!irc_.start_join(input.substr(6), &problem)) irc_.note("refused", problem);
    } else if (input.rfind("/nick ", 0) == 0) {
        if (!irc_.change_nick(input.substr(6))) irc_.note("refused", "that cannot be a nickname here");
    } else if (input.rfind("/world ", 0) == 0) {
        std::string problem;
        if (!load_world_named(input.substr(7)) && !load_world(input.substr(7), &problem)) {
            irc_.note("refused", problem);
        }
    } else if (input.rfind("/gesture ", 0) == 0) {
        irc_.send_gesture(input.substr(9));
    } else if (input[0] == '/') {
        irc_.note("refused", "There is no command " + input.substr(0, input.find(' ')) +
                             ". There are /me, /w, /join, /nick, /world and /gesture.");
    } else if (!irc_.say(input)) {
        irc_.note("refused", irc_.is_joined() ? "That was too much at once; try again in a moment."
                                              : "Nobody hears you: you are not in a channel.");
    }
}

void ClientApp::open_web_link(const std::string& address) {
    // World files come from strangers, and "opening" could also mean starting a program.
    const std::string low = vchat::ascii_lower(address);
    if (low.rfind("http://", 0) != 0 && low.rfind("https://", 0) != 0 && low.rfind("mailto:", 0) != 0) {
        irc_.note("refused", "This link does not lead to a web page, so it was not opened: " + address);
        return;
    }
    std::string url;
    for (const char c : address) {
        const auto b = static_cast<unsigned char>(c);
        if (b > 0x20u && b < 0x7Fu && std::strchr("\"<>\\^`{|}", c) == nullptr) {
            url.push_back(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned>(b));
            url += hex;
        }
    }
    if (cfg_.headless) {
        irc_.note("notice", "A link to " + url);
    } else if (!SDL_OpenURL(url.c_str())) {
        irc_.note("error", "Could not open " + url + ": " + SDL_GetError());
    }
}

void ClientApp::activate_hotlink(int hotlink_idx) {
    if (hotlink_idx < 0 || static_cast<size_t>(hotlink_idx) >= scene_.hotlinks().size()) return;
    const auto link = scene_.hotlinks()[static_cast<size_t>(hotlink_idx)];      // a copy: portals replace the world
    if (link.kind == vchat::hotlinks::kWebLink) {
        if (!link.address.empty()) open_web_link(link.address);
        return;
    }
    if (link.kind == vchat::hotlinks::kPortal) {
        travel_problem_.clear();
        if (!link.enabled) {
            travel_problem_ = "The portal " + link.object + " is closed.";
            irc_.note("notice", travel_problem_);
            return;
        }
        audio_.trigger("PORTAL");
        const Travel travel{link.channel, world_of_channel(link.channel), link.destination, Clock::now() + kTravelTime};
        if (!irc_.is_connected() || link.channel.empty() ||
            (irc_.is_joined() && same(irc_.channel(), link.channel))) {
            arrive(travel);
        } else if (irc_.start_join(link.channel, &travel_problem_, scene_.channel_bytes(static_cast<size_t>(hotlink_idx)))) {
            travel_ = travel;                   // see sync_irc_events
        } else {
            irc_.note("refused", travel_problem_);
        }
    }
}

void ClientApp::stand_at(const std::array<double, 6>& d) {
    if (!std::all_of(d.begin(), d.end(), [](double v) { return std::fabs(v) < 1e6; })) return;
    avatar_cam_.x = static_cast<float>(d[0]);
    avatar_cam_.y = static_cast<float>(d[1]);
    avatar_cam_.z = static_cast<float>(d[2]);
    if (std::hypot(d[3], d[5]) > 1e-4) {
        avatar_cam_.yaw = static_cast<float>(vchat::worldfolder::bearing_from_dir(d[3], d[5]) * kPi / 180.0);
    }
    tell_place();
}

void ClientApp::arrive(const Travel& travel) {
    std::string problem;
    if (!travel.world.empty() && !same(travel.world, scene_.name()) && !load_world_named(travel.world, &problem)) {
        irc_.note("notice", "You see " + scene_.name() + " still: " + problem + ".");
    } else if (travel.destination) {
        stand_at(*travel.destination);
    }
    arrived_ = travel;
    arrived_->until = Clock::now() + kTravelTime;
}

int ClientApp::link_at(float x, float y) const {
    if (!window_ || !scene_.loaded() || ui_.wants_mouse()) return -1;
    Pane view = ui_.classic_viewport();
    if (view.w <= 0) SDL_GetWindowSize(window_, &view.w, &view.h);
    if (!view.contains(x, y)) return -1;
    const auto hit = scene_.pick_hotlink(active_camera(), view.w, view.h, x - static_cast<float>(view.x),
                                         y - static_cast<float>(view.y));
    return hit ? hit->hotlink_index : -1;
}

void ClientApp::handle_sdl_events(bool& running) {
    SDL_Event ev;
    if (cfg_.headless) {
        // SDL turns Ctrl+C and a polite kill into this event, so it has to be looked for here too.
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
                quit_requested_ = true;
            }
        }
        return;
    }
    while (SDL_PollEvent(&ev)) {
#ifdef OPENVCHAT_HAS_IMGUI
        if (ImGui::GetCurrentContext()) {
#ifdef __EMSCRIPTEN__
            if (web_text::take(ev)) continue;
#endif
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }
#endif
        switch (ev.type) {
            case SDL_EVENT_QUIT:
                running = false;
                quit_requested_ = true;
                break;
#if defined(OPENVCHAT_HAS_IMGUI) && !defined(__EMSCRIPTEN__)
            case SDL_EVENT_DROP_FILE:
                if (ev.drop.data) ui_.offer_custom_avatar(ev.drop.data);
                break;
#endif
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED: {
                int pw = 0, ph = 0;
                SDL_GetWindowSizeInPixels(window_, &pw, &ph);
                if (renderer_ && pw > 0 && ph > 0) {
                    renderer_->resize(pw, ph);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED:
                open_gamepad_if_available();
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (gamepad_ && SDL_GetGamepadID(gamepad_) == ev.gdevice.which) {
                    SDL_CloseGamepad(gamepad_);
                    gamepad_ = nullptr;
                }
                break;
            case SDL_EVENT_KEY_DOWN:
                // With Ctrl or Alt they are the classic window's commands and menus.
                if (cfg_.renderer == RendererMode::Classic && (ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) break;
                if (!ui_.uses_key(ev.key.scancode) && !ev.key.repeat) {
                    const SDL_Scancode sc = ev.key.scancode;
                    if (sc == cfg_.keys.focus_chat || sc == SDL_SCANCODE_KP_ENTER) {
                        ui_.focus_chat();
                    } else if (sc == cfg_.keys.toggle_camera) {
                        overview_mode_ = !overview_mode_;
                    } else if (sc == cfg_.keys.toggle_renderer) {
                        const RendererMode next = (cfg_.renderer == RendererMode::Classic)
                            ? RendererMode::Modern : RendererMode::Classic;
                        (void)switch_renderer(next);
                    } else if (sc == cfg_.keys.gesture_wave) gesture("wave");
                    else if (sc == cfg_.keys.gesture_happy) gesture("happy");
                    else if (sc == cfg_.keys.gesture_flirt) gesture("flirt");
                    else if (sc == cfg_.keys.gesture_shrug) gesture("shrug");
                    else if (sc == cfg_.keys.gesture_sad) gesture("sad");
                    else if (sc == cfg_.keys.gesture_angry) gesture("angry");
                    else if (sc == cfg_.keys.gesture_silly) gesture("silly");
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!ui_.wants_mouse()) {
                    if (ev.button.button == SDL_BUTTON_RIGHT) {
                        mouse_looking_ = true;
                    } else if (ev.button.button == SDL_BUTTON_LEFT) {
                        activate_hotlink(link_at(ev.button.x, ev.button.y));
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_RIGHT) {
                    mouse_looking_ = false;
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (mouse_looking_) {
                    avatar_cam_.yaw += ev.motion.xrel * 0.005f;
                    avatar_cam_.pitch = std::clamp(avatar_cam_.pitch - ev.motion.yrel * 0.004f, -1.2f, 1.2f);
                } else {
                    hovered_hotlink_ = link_at(ev.motion.x, ev.motion.y);
                    if (hovered_hotlink_ >= 0) {
                        const auto& l = scene_.hotlinks()[static_cast<size_t>(hovered_hotlink_)];
                        hovered_status_ = l.description.empty()
                            ? (l.kind + ": " + l.object)
                            : l.description;
                        if (l.kind == vchat::hotlinks::kWebLink) hovered_status_ += " (" + l.address + ")";
                    } else {
                        hovered_status_.clear();
                    }
                }
                break;
            default:
                break;
        }
    }
}

void ClientApp::update_movement(float dt) {
    if (cfg_.headless) return;

    int num_keys = 0;
    const bool* keys = SDL_GetKeyboardState(&num_keys);
    const bool command = cfg_.renderer == RendererMode::Classic && (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT));
    auto held = [&](SDL_Scancode sc) {
        return sc > 0 && static_cast<int>(sc) < num_keys && keys[sc] && !command && !ui_.uses_key(sc);
    };

    float forward = 0.0f;
    float strafe = 0.0f;
    float turn = 0.0f;
    float climb = 0.0f;

    if (held(cfg_.keys.move_forward) || held(SDL_SCANCODE_UP)) forward += 1.0f;
    if (held(cfg_.keys.move_backward) || held(SDL_SCANCODE_DOWN)) forward -= 1.0f;
    if (held(cfg_.keys.turn_left) || held(SDL_SCANCODE_LEFT)) turn -= 1.0f;
    if (held(cfg_.keys.turn_right) || held(SDL_SCANCODE_RIGHT)) turn += 1.0f;
    if (held(cfg_.keys.strafe_left)) strafe -= 1.0f;
    if (held(cfg_.keys.strafe_right)) strafe += 1.0f;
    if (held(cfg_.keys.move_up)) climb += 1.0f;
    if (held(cfg_.keys.move_down)) climb -= 1.0f;

    // Gamepad analog sticks + triggers
    if (gamepad_) {
        auto axis = [&](SDL_GamepadAxis a) {
            const float v = static_cast<float>(SDL_GetGamepadAxis(gamepad_, a)) / 32767.0f;
            return (std::fabs(v) > 0.18f) ? v : 0.0f;
        };
        forward -= axis(SDL_GAMEPAD_AXIS_LEFTY);
        strafe += axis(SDL_GAMEPAD_AXIS_LEFTX);
        turn += axis(SDL_GAMEPAD_AXIS_RIGHTX);
        avatar_cam_.pitch = std::clamp(avatar_cam_.pitch - axis(SDL_GAMEPAD_AXIS_RIGHTY) * 1.4f * dt, -1.2f, 1.2f);
    }

    const float move_speed = 4.5f;
    const float turn_speed = 1.9f;
    avatar_cam_.yaw += turn * turn_speed * dt;

    const float sy = std::sin(avatar_cam_.yaw);
    const float cy = std::cos(avatar_cam_.yaw);
    const float dx = (sy * forward + cy * strafe) * move_speed * dt;
    const float dz = (cy * forward - sy * strafe) * move_speed * dt;
    const float dy = climb * 2.5f * dt;

    if (std::fabs(dx) > 1e-6f || std::fabs(dz) > 1e-6f || std::fabs(dy) > 1e-6f) {
        float nx = avatar_cam_.x + dx;
        float nz = avatar_cam_.z + dz;
        float ny = avatar_cam_.y + dy;
        if (scene_.folder()) {
            const auto mv = scene_.folder()->clip_move(avatar_cam_.x, avatar_cam_.z, nx, nz);
            nx = static_cast<float>(mv.x);
            nz = static_cast<float>(mv.z);
            ny = static_cast<float>(scene_.folder()->clamp_y(ny));
            if (mv.blocked) {
                const auto now = std::chrono::steady_clock::now();
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_collide_sfx_).count() > 500) {
                    audio_.trigger("COLLIDE");
                    last_collide_sfx_ = now;
                }
            }
        }
        avatar_cam_.x = nx;
        avatar_cam_.y = ny;
        avatar_cam_.z = nz;

        // Check walk-in portals (`portal01`, etc.) with 2s cooldown.
        if (auto pidx = scene_.check_walk_in_portal(nx, nz)) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_portal_time_).count() > 2000) {
                last_portal_time_ = now;
                activate_hotlink(*pidx);
            }
        }
    }

    // Update IRC place (rate-limited inside IrcSession to V-Chat 2.0's adaptive interval).
    vchat::chatproto::Place p;
    p.x = avatar_cam_.x;
    p.y = avatar_cam_.y;
    p.z = avatar_cam_.z;
    p.heading = vchat::chatproto::heading_from_bearing(avatar_cam_.yaw * 180.0 / kPi);
    irc_.update_place(p, false);
}

void ClientApp::sync_irc_events() {
    const auto fresh = irc_.events_since(last_seen_event_);
    for (const auto& ev : fresh) {
        last_seen_event_ = std::max(last_seen_event_, ev.seq);
        chat_log_.push_back(ev);
        if (ev.kind == "arrived") {
            audio_.trigger("ENTRY");
            a11y_.announce_arrival(ev.who, true);
        } else if (ev.kind == "left") {
            audio_.trigger("EXIT");
            a11y_.announce_arrival(ev.who, false);
        } else if (ev.kind == "said") {
            a11y_.announce_chat(ev.who, ev.text);
        } else if (ev.kind == "whisper") {
            a11y_.announce_whisper(ev.who, ev.text);
        } else if (ev.kind == "gesture") {
            a11y_.announce_gesture(ev.who, ev.gesture);
        } else if (ev.kind == "action") {
            a11y_.announce_gesture(ev.who, ev.text);
        } else if (ev.kind == "error" || ev.kind == "disconnected" || ev.kind == "refused") {
            a11y_.announce_system(ev.text);
            if (cfg_.headless) std::cerr << "openvchat-client: " << ev.text << std::endl;
        }
        if (travel_ && ev.kind == "joined" && same(ev.channel, travel_->channel)) {
            const Travel travel = *travel_;
            travel_.reset();
            arrive(travel);
        }
    }
    // The answer may have come since those events were fetched: then we are in, and its event comes next.
    if (travel_ && !irc_.is_joining() && !(irc_.is_joined() && same(irc_.channel(), travel_->channel))) {
        travel_problem_ = irc_.last_refusal().empty() ? "The connection ended on the way." : irc_.last_refusal();
        travel_.reset();
    } else if (travel_ && Clock::now() > travel_->until) {
        travel_problem_ = travel_->channel + " did not answer.";
        irc_.note("refused", travel_problem_);
        travel_.reset();
    }
    while (chat_log_.size() > 300) {
        chat_log_.erase(chat_log_.begin());
    }

    // Process topic-driven world switches safely on main thread.
    std::string target_world;
    {
        std::lock_guard<std::mutex> lk(topic_mu_);
        if (!pending_topic_world_.empty()) {
            target_world = std::move(pending_topic_world_);
            pending_topic_world_.clear();
        }
    }
    if (!target_world.empty() && !same(target_world, scene_.name())) {
        std::string problem;
        if (!load_world_named(target_world, &problem)) {
            irc_.note("notice", "This channel is in the world " + target_world + ", but " + problem + ".");
        } else if (arrived_ && arrived_->destination && Clock::now() < arrived_->until) {
            stand_at(*arrived_->destination);
        }
    }
}

std::vector<AvatarBillboard> ClientApp::build_billboards() const {
    const auto cam = active_camera();
    std::vector<AvatarBillboard> out;
    for (const auto& m : irc_.members()) {
        if (!m.place.has_value()) continue;
        AvatarBillboard bb;
        bb.nick = m.nick;
        bb.avatar_file = m.avatar_file.empty() ? "Default.png" : m.avatar_file;
        bb.x = m.place->x;
        bb.y = m.place->y;
        bb.z = m.place->z;
        bb.frame_index = resolve_member_frame(m, cam);
        bb.is_back_view = (bb.frame_index == vchat::avatar::BACK);
        out.push_back(std::move(bb));
    }
    return out;
}

std::string ClientApp::build_state_json() const {
    const double bearing = std::fmod(avatar_cam_.yaw * 180.0 / kPi, 360.0);
    const double norm_bearing = (bearing < 0.0) ? bearing + 360.0 : bearing;
    std::ostringstream oss;
    oss << "{\"ok\":true"
        << ",\"nick\":\"" << json_escape(irc_.nick()) << "\""
        << ",\"server\":\"" << json_escape(irc_.server()) << ":" << irc_.port() << "\""
        << ",\"connected\":" << (irc_.is_connected() ? "true" : "false")
        << ",\"connecting\":" << (irc_.phase() == IrcSession::Phase::Connecting ? "true" : "false")
        << ",\"last_error\":\"" << json_escape(irc_.last_error()) << "\""
        << ",\"joined\":" << (irc_.is_joined() ? "true" : "false")
        << ",\"channel\":\"" << (irc_.is_joined() ? json_escape(irc_.channel()) : std::string()) << "\""
        << ",\"world\":\"" << json_escape(scene_.name()) << "\""
        << ",\"renderer\":\"" << json_escape(renderer_ ? renderer_->backend_name() : "none") << "\""
        << ",\"camera_mode\":\"" << (overview_mode_ ? "overview" : "avatar") << "\""
        << ",\"me\":{\"at\":[" << format_num(avatar_cam_.x) << "," << format_num(avatar_cam_.y)
        << "," << format_num(avatar_cam_.z) << "]"
        << ",\"bearing\":" << format_num(norm_bearing)
        << ",\"facing\":\"" << vchat::worldfolder::compass_from_bearing(norm_bearing) << "\""
        << ",\"avatar\":\"" << json_escape(irc_.avatar_file()) << "\"}"
        << ",\"people\":[";
    const auto members = irc_.members();
    for (size_t i = 0; i < members.size(); ++i) {
        const auto& m = members[i];
        if (i > 0) oss << ",";
        oss << "{\"nick\":\"" << json_escape(m.nick) << "\""
            << ",\"uses_vchat\":" << (m.uses_vchat ? "true" : "false");
        if (!m.avatar_file.empty()) {
            oss << ",\"avatar\":\"" << json_escape(m.avatar_file) << "\"";
        }
        if (m.place.has_value()) {
            const double dx = m.place->x - avatar_cam_.x;
            const double dz = m.place->z - avatar_cam_.z;
            const double dist = std::hypot(dx, dz);
            const double mb = m.place->bearing();
            const char* dir_str = (dist > 0.05)
                ? vchat::worldfolder::compass_from_bearing(vchat::worldfolder::bearing_from_dir(dx, dz))
                : "here";
            oss << ",\"at\":[" << format_num(m.place->x) << "," << format_num(m.place->y)
                << "," << format_num(m.place->z) << "]"
                << ",\"facing\":\"" << vchat::worldfolder::compass_from_bearing(mb) << "\""
                << ",\"distance\":" << format_num(dist)
                << ",\"direction\":\"" << dir_str << "\"";
        }
        if (!m.last_gesture.empty()) {
            oss << ",\"last_gesture\":\"" << json_escape(m.last_gesture) << "\"";
        }
        oss << "}";
    }
    oss << "],\"portals\":[";
    bool first_p = true;
    for (const auto& l : scene_.hotlinks()) {
        if (l.kind != vchat::hotlinks::kPortal) continue;
        if (!first_p) oss << ",";
        first_p = false;
        oss << "{\"object\":\"" << json_escape(l.object) << "\""
            << ",\"leads_to\":\"" << json_escape(l.channel) << "\""
            << ",\"server\":\"" << json_escape(l.server) << "\""
            << ",\"walk_in\":" << (l.walk_in ? "true" : "false")
            << ",\"enabled\":" << (l.enabled ? "true" : "false") << "}";
    }
    oss << "],\"events\":[";                    // not chat_log_, which the person at the window can clear
    const auto events = irc_.events_since(last_seen_event_ > 50 ? last_seen_event_ - 50 : 0);
    for (size_t i = 0; i < events.size(); ++i) {
        const auto& e = events[i];
        if (i > 0) oss << ",";
        oss << "{\"n\":" << e.seq
            << ",\"kind\":\"" << json_escape(e.kind) << "\""
            << ",\"time\":\"" << json_escape(e.time_str) << "\""
            << ",\"who\":\"" << json_escape(e.who) << "\""
            << ",\"text\":\"" << json_escape(e.text) << "\""
            << ",\"gesture\":\"" << json_escape(e.gesture) << "\"}";
    }
    oss << "],\"accessibility\":[";
    const auto a11y_items = a11y_.recent(30);
    for (size_t i = 0; i < a11y_items.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"seq\":" << a11y_items[i].seq
            << ",\"category\":\"" << json_escape(a11y_items[i].category) << "\""
            << ",\"text\":\"" << json_escape(a11y_items[i].text) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

void ClientApp::handle_agent_command(const std::string& body_json, AgentReply& reply) {
    const auto cmd = text::JsonObject::parse(body_json);
    if (!cmd) return refuse(reply, 400, "the command is not a JSON object");
    const std::string op = cmd->string("op");
    std::string problem;

    if (op == "say") {
        if (!irc_.say(cmd->string("text"))) {
            return refuse(reply, 400, !irc_.is_joined() ? "not joined to a channel"
                                      : cmd->string("text").empty() ? "there is no text to say"
                                      : "too much is waiting to be sent; try again in a moment");
        }
    } else if (op == "whisper") {
        if (!irc_.whisper(cmd->string("nick"), cmd->string("text"))) {
            return refuse(reply, 400, irc_.is_connected() ? "whispering takes a nickname and some text"
                                                          : "not connected");
        }
    } else if (op == "gesture") {
        if (!irc_.send_gesture(cmd->string("gesture"))) {
            return refuse(reply, 400, "unknown gesture or not joined");
        }
    } else if (op == "walk") {
        const double tx = cmd->number("x").value_or(avatar_cam_.x);
        const double tz = cmd->number("z").value_or(avatar_cam_.z);
        const double dx = tx - avatar_cam_.x;
        const double dz = tz - avatar_cam_.z;
        if (std::hypot(dx, dz) > 1e-4) {
            avatar_cam_.yaw = static_cast<float>(vchat::worldfolder::bearing_from_dir(dx, dz) * kPi / 180.0);
        }
        if (scene_.folder()) {
            const auto mv = scene_.folder()->clip_move(avatar_cam_.x, avatar_cam_.z, tx, tz);
            avatar_cam_.x = static_cast<float>(mv.x);
            avatar_cam_.z = static_cast<float>(mv.z);
        } else {
            avatar_cam_.x = static_cast<float>(tx);
            avatar_cam_.z = static_cast<float>(tz);
        }
        tell_place();
    } else if (op == "face") {
        avatar_cam_.yaw = static_cast<float>(std::fmod(cmd->number("bearing").value_or(0.0), 360.0) * kPi / 180.0);
        tell_place();
    } else if (op == "load_world") {
        const std::string world = cmd->string("world");
        if (is_network_path(world)) return refuse(reply, 400, "worlds are opened from this computer only");
        if (!load_world_named(world) && !load_world(world, &problem)) return refuse(reply, 400, problem);
    } else if (op == "set_renderer") {
        const std::string mode = vchat::ascii_lower(cmd->string("mode"));
        if (!switch_renderer(mode == "classic" ? RendererMode::Classic : RendererMode::Modern, &problem)) {
            return refuse(reply, 500, problem);
        }
    } else if (op == "set_camera") {
        const std::string mode = vchat::ascii_lower(cmd->string("mode"));
        if (mode == "overview") overview_mode_ = true;
        else if (mode == "avatar") overview_mode_ = false;
        if (const auto pitch = cmd->number("pitch")) {
            const float rad = static_cast<float>(std::clamp(*pitch, -80.0, 80.0) * kPi / 180.0);
            (overview_mode_ ? overview_cam_ : avatar_cam_).pitch = rad;
        }
        const auto y = cmd->number("y");
        if (y && !overview_mode_) {
            avatar_cam_.y = static_cast<float>(scene_.loaded() ? scene_.folder()->clamp_y(*y) : *y);
        }
    } else if (op == "connect") {
        IrcSession::ConnectParams cp = connect_params();
        cp.server = cmd->string("server", cp.server);
        cp.port = static_cast<int>(std::clamp(cmd->number("port").value_or(6667.0), 0.0, 65536.0));
        cp.tls = cmd->boolean("tls").value_or(false);
        cp.tls_pin = cmd->string("tls_pin", cfg_.pinned_certificate(cp.server, cp.port));
        cp.password = cmd->string("password");
        cp.nick = cmd->string("nick", cp.nick);
        cp.avatar = cmd->string("avatar", cp.avatar);
        cp.channel = cmd->string("channel");
        cp.code_page = static_cast<int>(cmd->number("code_page").value_or(cp.code_page));
        if (!irc_.start_connect(cp, &problem)) return refuse(reply, 400, problem);
        reply.more = [this](AgentReply& r) {
            if (irc_.phase() == IrcSession::Phase::Connecting) return false;
            if (irc_.is_connected()) r.json = build_state_json();
            else refuse(r, 400, irc_.last_error());
            return true;
        };
        return;
    } else if (op == "join") {
        const std::string channel = cmd->string("channel");
        const std::string world = cmd->string("world");
        if (is_network_path(world)) return refuse(reply, 400, "worlds are opened from this computer only");
        if (!irc_.start_join(channel, &problem)) return refuse(reply, 400, problem);
        const auto until = Clock::now() + kTravelTime;
        reply.more = [this, channel, world, until](AgentReply& r) {
            if (irc_.is_joining() && Clock::now() < until) return false;
            if (irc_.is_joining() || !irc_.last_refusal().empty() || !irc_.is_joined()) {
                refuse(r, 400, "could not join " + channel + ": " +
                       (irc_.last_refusal().empty() ? std::string("no answer") : irc_.last_refusal()));
                return true;
            }
            std::string err;
            if (!world.empty() && !same(world, scene_.name()) && !load_world_named(world) && !load_world(world, &err)) {
                irc_.note("notice", "Joined " + channel + ", but not its world: " + err);
            }
            r.json = build_state_json();
            return true;
        };
        return;
    } else if (op == "portal") {
        const std::string name = cmd->string("name");
        const auto& links = scene_.hotlinks();
        const auto it = std::find_if(links.begin(), links.end(),
                                     [&](const vchat::hotlinks::Hotlink& l) { return same(l.object, name); });
        if (it == links.end()) return refuse(reply, 404, "portal not found");
        activate_hotlink(static_cast<int>(it - links.begin()));
        reply.more = [this](AgentReply& r) {
            if (travel_) return false;
            if (travel_problem_.empty()) r.json = build_state_json();
            else refuse(r, 400, travel_problem_);
            return true;
        };
        if (!travel_) {                         // nothing to wait for
            const auto now = reply.more;
            reply.more = nullptr;
            (void)now(reply);
        }
        return;
    } else if (op == "motd") {                  // a server's house rules, often
        if (!irc_.is_connected()) return refuse(reply, 400, "not connected");
        const auto until = Clock::now() + std::chrono::seconds(3);
        reply.more = [this, until](AgentReply& r) {
            using State = MessageOfTheDay::State;
            const MessageOfTheDay motd = irc_.message_of_the_day();
            if ((motd.state == State::Waiting || motd.state == State::Receiving) && Clock::now() < until) return false;
            r.json = build_state_json();
            r.json.back() = ',';
            r.json += "\"motd\":{\"heading\":\"" + json_escape(motd.heading) + "\",\"text\":\"" + json_escape(motd.text) +
                      "\",\"complete\":" + (motd.state == State::Complete && !motd.truncated ? "true" : "false") + "}}";
            return true;
        };
        return;
    } else if (op == "leave") {
        irc_.leave_channel();
        if (cmd->boolean("disconnect").value_or(false)) irc_.disconnect();
    } else {
        return refuse(reply, 400, "unknown op: " + op);
    }
    reply.json = build_state_json();
}

bool ClientApp::step_frame(float dt_seconds) {
    bool running = !quit_requested_;
    handle_sdl_events(running);
    if (!running) return false;

    elapsed_ += dt_seconds;
    poll_pending_dialogs_and_imports();
    irc_.pump();
    sync_irc_events();

    if (agent_bridge_.running()) {
        agent_bridge_.poll_commands([this](const std::string& body, AgentReply& reply) {
            handle_agent_command(body, reply);
        });
    }

    update_movement(dt_seconds);
    scene_.tick(dt_seconds);
    audio_.update();

    ImDrawData* draw_data = nullptr;
    if (renderer_) {
        renderer_->begin_imgui_frame();
        // The window's frame still has pictures of the world and the renderer it was built with, so what
        // replaces those waits until it was shown. Chat too: "/world Den" is such a thing.
        std::vector<std::function<void()>> afterwards;
        UiCallbacks cb;
        cb.on_send_chat = [&](const std::string& t) { afterwards.push_back([this, t]() { handle_chat_command(t); }); };
        cb.on_send_whisper = [this](const std::string& n, const std::string& t) {
            if (!irc_.whisper(n, t)) irc_.note("refused", "That whisper to " + n + " was not sent.");
        };
        cb.on_gesture = [this](const std::string& g) { gesture(g); };
        cb.on_open_world = [&](const std::string& p) {
            afterwards.push_back([this, p]() {
                std::string problem;
                if (!load_world(p, &problem)) irc_.note("error", "Could not open that world: " + problem);
            });
        };
        cb.on_activate_hotlink = [&](int idx) { afterwards.push_back([this, idx]() { activate_hotlink(idx); }); };
        cb.on_disconnect = [this]() { irc_.disconnect(); };
        cb.on_join_channel = [this](const std::string& ch) {
            std::string problem;
            if (!irc_.start_join(ch, &problem)) irc_.note("refused", problem);
        };
        cb.on_switch_renderer = [&](RendererMode m) {
            if (m != cfg_.renderer) afterwards.push_back([this, m]() { (void)switch_renderer(m); });
        };
        cb.on_toggle_camera = [this]() { overview_mode_ = !overview_mode_; };
        cb.on_go_to_entry = [this]() { go_to_entry(); };
        cb.on_find_member = [this](const RemoteMember& member) { walk_up_to(member); };
        cb.on_set_ignored = [this](const std::string& nick, bool ignored) {
            if (!irc_.set_ignored(nick, ignored)) irc_.note("refused", nick + " is not here any more.");
        };
        cb.on_clear_history = [this]() { chat_log_.clear(); };
        cb.on_problem = [this](const std::string& problem) { irc_.note("error", problem); };
        cb.on_exit = [this]() { quit_requested_ = true; };
        cb.on_request_motd = [this]() { return irc_.request_motd(); };
        cb.on_change_nick = [this](const std::string& nick) { return irc_.change_nick(nick); };
        cb.on_set_avatar = [this](const std::string& file) { set_avatar(file); };
        cb.on_avatar_files_changed = [this](const std::string& file) { scene_.refresh_avatar(file); };
        cb.portrait = [this]() -> void* {
            if (renderer_->mode() != RendererMode::Classic) return nullptr;
            const AvatarSheet* sheet = scene_.get_or_load_avatar(cfg_.avatar);
            return sheet ? static_cast<ClassicRenderer*>(renderer_.get())->portrait(*sheet) : nullptr;
        };
        cb.on_connect = [this]() { connect_from_settings(); };
        cb.on_trust_certificate = [this]() {
            cfg_.pin_certificate(irc_.server(), irc_.port(), irc_.untrusted_certificate());
            connect_from_settings();
        };
        cb.on_options_changed = [this]() {
            RenderOptions ropts;
            ropts.classic_palette = cfg_.classic_palette;
            ropts.msaa_samples = cfg_.msaa_samples;
            if (renderer_) renderer_->set_options(ropts);
            audio_.set_volume(cfg_.master_volume);
            audio_.set_muted(cfg_.muted);
            a11y_.update_settings(cfg_.accessibility);
            persist_config_if_interactive();
            refresh_world_list();
            refresh_asset_inventory();
        };
        cb.on_save_settings = [this]() { persist_config_if_interactive(); };
        cb.on_browse_vchat_folder = [this]() { open_folder_dialog(1); };
        cb.on_browse_hd_pack_folder = [this]() { open_folder_dialog(2); };
        cb.on_import_vchat_archive = [this]() { open_archive_dialog(); };
        cb.on_autodetect_vchat = [this]() {
            const auto found = detect_vchat_installs();
            if (found.empty()) {
                asset_setup_.status_message =
                    "No existing Microsoft V-Chat 2.0 installation found. Download from MS V-Chat Museum "
                    "or archive.org above, then click 'Import Installer / Archive'.";
            } else {
                begin_asset_import(found.front());
            }
        };
        cb.on_rescan_vchat = [this]() { refresh_asset_inventory(); };
        cb.on_launch_inno_installer = [this](const std::string& p) {
#ifdef _WIN32
            std::wstring wide(p.size() + 1, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
            ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            asset_setup_.status_message = "Launched installer. Finish setup, then click 'Auto-Detect Installed V-Chat'.";
#else
            (void)this;
            (void)p;
#endif
        };
        cb.on_open_url = [this](const std::string& url) { open_web_link(url); };

        draw_data = ui_.build_frame(cfg_, scene_, irc_, renderer_->backend_name(),
                                    hovered_status_, discovered_worlds_, chat_log_,
                                    a11y_.recent(60), asset_setup_, overview_mode_, display_scale(), cb);
        if (renderer_->mode() == RendererMode::Classic) {
            static_cast<ClassicRenderer*>(renderer_.get())->set_viewport(ui_.classic_viewport());
        }

        const auto billboards = build_billboards();
        renderer_->render_frame(scene_, active_camera(), billboards, elapsed_, draw_data);

        if (agent_bridge_.running()) {
            std::vector<uint8_t> rgba;
            int rw = 0, rh = 0;
            const bool got = agent_bridge_.frame_wanted() && renderer_->readback_rgba(rgba, rw, rh);
            agent_bridge_.publish_state(build_state_json(), got ? rgba.data() : nullptr, rw, rh);
        }
        for (const auto& what : afterwards) what();
    }

    return !quit_requested_;
}

bool ClientApp::save_screenshot(const std::string& png_path) {
    if (!renderer_) return false;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (!renderer_->readback_rgba(rgba, w, h)) return false;
    const auto png = encode_rgba_png(rgba.data(), w, h);
    vchat::write_file_bytes(png_path, png);
    return true;
}

#ifdef __EMSCRIPTEN__
namespace {
struct EmLoopState {
    ClientApp* app = nullptr;
    std::chrono::steady_clock::time_point prev;
} state;
} // namespace

// client/web/index.html calls this when the files that were chosen are in the browser's memory.
extern "C" EMSCRIPTEN_KEEPALIVE void openvchat_use_folder(const char* path) {
    if (state.app) state.app->use_folder(path);
}
#endif

int ClientApp::run() {
#ifdef __EMSCRIPTEN__
    state.app = this;
    state.prev = std::chrono::steady_clock::now();
    emscripten_set_main_loop_arg(
        [](void* ud) {
            auto* st = static_cast<EmLoopState*>(ud);
            const auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - st->prev).count();
            st->prev = now;
            dt = std::clamp(dt, 0.001f, 0.1f);
            if (!st->app->step_frame(dt)) {
                emscripten_cancel_main_loop();
            }
        },
        &state, 0, false);
    return 0;
#else
    auto prev = std::chrono::steady_clock::now();
    int frames = 0;
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        dt = std::clamp(dt, 0.001f, 0.1f);

        if (!step_frame(dt)) break;
        frames++;

        if (!cfg_.screenshot_path.empty() && frames == 1) {
            (void)save_screenshot(cfg_.screenshot_path);
            if (cfg_.headless && cfg_.max_frames == 0) break;
        }
        if (cfg_.max_frames > 0 && frames >= cfg_.max_frames) break;
        if (cfg_.headless) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }
    return 0;
#endif
}

} // namespace openvchat
