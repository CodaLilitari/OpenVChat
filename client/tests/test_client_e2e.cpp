// OpenVChat SDL3 Client — End-to-end tests for Classic & Modern renderers, sound.htm, IRC, and Lane C bridge.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "client_app.hpp"
#include "classic_layout.hpp"
#include <cmath>
#include "renderer_modern.hpp"

#include "vchat/vchat.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_passed = 0;
int g_failed = 0;

void fail(const char* expr, const char* file, int line, const std::string& extra = "") {
    std::cerr << "FAIL " << file << ":" << line << ": " << expr;
    if (!extra.empty()) std::cerr << " (" << extra << ")";
    std::cerr << "\n";
    g_failed++;
}

#define CHECK(expr) do { if (!(expr)) { fail(#expr, __FILE__, __LINE__); return; } } while (0)

size_t count_non_bg_pixels(const std::vector<uint8_t>& rgba, uint32_t bg_argb) {
    const uint8_t br = static_cast<uint8_t>((bg_argb >> 16) & 0xFFu);
    const uint8_t bg = static_cast<uint8_t>((bg_argb >> 8) & 0xFFu);
    const uint8_t bb = static_cast<uint8_t>(bg_argb & 0xFFu);
    size_t non_bg = 0;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        const int dr = std::abs(int(rgba[i + 0]) - int(br));
        const int dg = std::abs(int(rgba[i + 1]) - int(bg));
        const int db = std::abs(int(rgba[i + 2]) - int(bb));
        if (dr + dg + db > 12) non_bg++;
    }
    return non_bg;
}

std::string make_synthetic_world(const fs::path& dir) {
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "Data", ec);
    fs::create_directories(dir / "Images", ec);
    fs::create_directories(dir / "Sounds", ec);

    // Build a textured wall + floor + lit cube directly in front of entry camera (0, 1.5, 0) facing +Z
    vchat::wdb::Mesh mesh;
    mesh.vertices = {
        {-3.0f, 0.0f, 6.0f}, {3.0f, 0.0f, 6.0f},
        {3.0f, 4.0f, 6.0f},  {-3.0f, 4.0f, 6.0f},
        {-4.0f, 0.0f, -2.0f}, {4.0f, 0.0f, -2.0f},
        {4.0f, 0.0f, 8.0f},  {-4.0f, 0.0f, 8.0f}
    };
    mesh.normals = {{0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}};
    mesh.faces = {
        vchat::wdb::Face{{0, 1, 2, 3}, {0, 0, 0, 0}, 0, vchat::wdb::kWrapU | vchat::wdb::kWrapV},
        vchat::wdb::Face{{4, 5, 6, 7}, {1, 1, 1, 1}, 1, 0}
    };
    mesh.quality = vchat::wdb::kQualityGouraud;
    mesh.uvs = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}
    };
    mesh.vertex_colours.assign(8, 0xFFFFFFFFu);

    vchat::wdb::Surface s0;
    s0.colour = 0xFFFFFFFFu;
    s0.texture = "wall.gif";
    vchat::wdb::Surface s1;
    s1.colour = 0xFFCC8844u;
    mesh.surfaces = {s0, s1};

    vchat::wdb::Light amb;
    amb.type = vchat::wdb::kLightAmbient;
    amb.colour = 0xFF888888u;

    vchat::wdb::Frame av;
    av.name = "avatar";
    av.transform[12] = 0.0f;
    av.transform[13] = 1.5f;
    av.transform[14] = 0.0f;

    vchat::wdb::Frame box;
    box.name = "portal01";
    box.meshes = {mesh};

    vchat::wdb::World world;
    world.background = 0xFF102030u;
    world.top = 10.0;
    world.bottom = 0.0;
    world.walls = {vchat::wdb::Wall{-5.0, 5.0, 5.0, 5.0}};
    world.root.lights = {amb};
    world.root.children = {av, box};
    world.save((dir / "Data" / "world.wdb").string());

    // Palette
    vchat::palette::Palette pal;
    pal.colours.resize(256);
    for (int i = 0; i < 256; ++i) {
        pal.colours[static_cast<size_t>(i)] = vchat::png8::RGB{
            static_cast<uint8_t>((i * 5) & 255),
            static_cast<uint8_t>((i * 7) & 255),
            static_cast<uint8_t>((i * 11) & 255)
        };
    }
    pal.colours[250] = {0, 255, 0};
    pal.save((dir / "Data" / "world.pal").string());

    // Texture GIF
    vchat::png8::IndexedImage tex;
    tex.width = 16; tex.height = 16;
    tex.palette = {{220, 60, 40}, {240, 220, 80}, {40, 160, 220}, {0, 255, 0}};
    tex.pixels.resize(256);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            tex.pixels[static_cast<size_t>(y * 16 + x)] = static_cast<uint8_t>(((x / 4) + (y / 4)) % 3);
        }
    }
    vchat::gif::save(tex, (dir / "Images" / "wall.gif").string());

    // Hotlinks
    vchat::hotlinks::save({
        vchat::hotlinks::Hotlink{
            "portal01", vchat::hotlinks::kPortal, "", "127.0.0.1", "#V-ChatLobby",
            "Portal to Lobby", false, true, true, 100.0, std::nullopt
        }
    }, (dir / "Data" / "hotlinks.txt").string());

    // sound.htm with Mix + Loop + Channel
    const std::string sound_htm =
        "<HTML><BODY><object CLASSID=\"clsid:29C8D820-0835-11D1-BE97-0000F803A923\">\r\n"
        "<PARAM name=\"Nodes(1)\" value=\"Channel,Name:BACKGND01,InitFlags:7\">\r\n"
        "<PARAM name=\"Nodes(2)\" value=\"Channel,Name:COLLIDE01,InitFlags:7\">\r\n"
        "<PARAM name=\"Nodes(3)\" value=\"URLWav,Name:BACKGND01-01,URL:song.wav,CacheTime:1000\">\r\n"
        "<PARAM name=\"Nodes(4)\" value=\"URLWav,Name:BACKGND01-02,URL:song2.wav,CacheTime:1000\">\r\n"
        "<PARAM name=\"Nodes(5)\" value=\"URLWav,Name:COLLIDE01-01,URL:collide.wav,CacheTime:1000\">\r\n"
        "<PARAM name=\"Nodes(6)\" value=\"Loop,Iterations:-1\">\r\n"
        "<PARAM name=\"Nodes(7)\" value=\"Loop,Iterations:-1\">\r\n"
        "<PARAM name=\"Nodes(8)\" value=Mix>\r\n"
        "<PARAM name=\"Connections(1)\" value=\"1:1-8:21\">\r\n"
        "<PARAM name=\"Connections(2)\" value=\"2:1-5:1\">\r\n"
        "<PARAM name=\"Connections(3)\" value=\"3:1-6:1\">\r\n"
        "<PARAM name=\"Connections(4)\" value=\"4:1-7:1\">\r\n"
        "<PARAM name=\"Connections(5)\" value=\"6:2-8:1\">\r\n"
        "<PARAM name=\"Connections(6)\" value=\"7:2-8:2\">\r\n"
        "</object></BODY></HTML>\r\n";
    vchat::write_file_bytes((dir / "Sounds" / "sound.htm").string(),
                            std::vector<uint8_t>(sound_htm.begin(), sound_htm.end()));

    return dir.string();
}

std::string http_request(int port, const std::string& req_bytes) {
#ifdef _WIN32
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return {};
#else
    int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return {};
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        return {};
    }
    ::send(s, req_bytes.data(), static_cast<int>(req_bytes.size()), 0);
    std::string resp;
    char buf[4096];
    while (true) {
        int n = static_cast<int>(::recv(s, buf, sizeof(buf), 0));
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
#ifdef _WIN32
    closesocket(s);
#else
    ::close(s);
#endif
    return resp;
}

void test_modern_avatar_filter(openvchat::ClientApp& app, const fs::path& world) {
    // A pure-red square on keyed green. A white row in each adjacent pose
    // makes accidental sampling across the atlas boundaries visible.
    fs::create_directories(world / "Avatars");
    vchat::png8::IndexedImage sheet;
    sheet.width = 128;
    sheet.height = 128 * 20;
    sheet.palette = {{0, 255, 0}, {255, 0, 0}, {255, 255, 255}};
    sheet.pixels.resize(sheet.width * sheet.height);
    for (int x = 0; x < 128; ++x) {
        sheet.pixels[(5 * 128 - 1) * 128 + x] = 2;
        sheet.pixels[(6 * 128) * 128 + x] = 2;
        if (x >= 35 && x < 93) {
            for (int y = 35; y < 93; ++y) sheet.pixels[(5 * 128 + y) * 128 + x] = 1;
        }
    }
    vchat::png8::save(sheet, (world / "Avatars" / "Filter.png").string());
    openvchat::RenderCamera camera;
    openvchat::AvatarBillboard person;
    person.avatar_file = "Filter.png";
    person.frame_index = 5;
    person.y = camera.y + .22f * person.height; // Center the sprite on screen.
    person.z = 1.8f;
    std::vector<uint8_t> empty, pose;
    int w = 0, h = 0;
    app.renderer()->render_frame(app.scene(), camera, {}, 0, nullptr);
    CHECK(app.renderer()->readback_rgba(empty, w, h));
    app.renderer()->render_frame(app.scene(), camera, {person}, 0, nullptr);
    CHECK(app.renderer()->readback_rgba(pose, w, h));
    CHECK(w == 320 && h == 240 && pose.size() == empty.size());
    int solid = 0, blended = 0, green = 0, outside = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto i = static_cast<size_t>(y * w + x) * 4;
            if (std::memcmp(&empty[i], &pose[i], 3) == 0) continue;
            if (x < 100 || x >= 220 || y < 60 || y >= 180) ++outside;
            if (pose[i + 1] > empty[i + 1] + 2) ++green;
            if (pose[i] == 255 && pose[i + 1] == 0 && pose[i + 2] == 0) ++solid;
            else if (pose[i] > empty[i] + 4 && pose[i] < 250) ++blended;
        }
    }
    std::cout << "  Avatar sampling: solid=" << solid << " blended=" << blended
              << " green fringe=" << green << " outside pose=" << outside << "\n";
    CHECK(solid > 5000 && blended > 20);
    CHECK(green == 0 && outside == 0);
    ++g_passed;
}

#ifdef OPENVCHAT_HAS_IMGUI
// A small off-axis portal with known screen coordinates. Drive both the
// software renderer and the actual mouse event handler on the dummy display.
void test_classic_projection(float scale) {
    using namespace openvchat;
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE));
    const auto tmp = fs::temp_directory_path() / ("openvchat-lens-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(tmp));
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); }
    } cleanup{tmp};
    const auto data = tmp / "Worlds" / "Test" / "Data";
    CHECK(fs::create_directories(data));
    vchat::wdb::Mesh mesh;
    mesh.vertices = {{1.8f, 1.8f, 8.f}, {2.2f, 1.8f, 8.f},
                     {2.2f, 2.2f, 8.f}, {1.8f, 2.2f, 8.f}};
    mesh.normals = {{0.f, 0.f, -1.f}};
    mesh.faces = {vchat::wdb::Face{{0, 1, 2, 3}, {0, 0, 0, 0}, 0, 0}};
    mesh.uvs.resize(mesh.vertices.size());
    mesh.surfaces.resize(1);
    mesh.surfaces.front().colour = 0xFFFFFFFFu;
    mesh.vertex_colours.assign(4, 0xFFFFFFFFu);
    vchat::wdb::Frame avatar, portal;
    avatar.name = "avatar";
    avatar.transform[13] = 1.5f;
    portal.name = "portal01";
    portal.meshes = {mesh};
    vchat::wdb::World world;
    world.background = 0xFF102030u;
    world.top = 10.0;
    world.root.children = {avatar, portal};
    world.save((data / "world.wdb").string());
    vchat::hotlinks::save({{"portal01", vchat::hotlinks::kPortal, "", "127.0.0.1",
        "#V-ChatTest", "Go", false, false, true, 100.0,
        std::array<double,6>{3.,1.5,0.,0.,0.,1.}}}, (data / "hotlinks.txt").string());

    ClientConfig cfg;
    cfg.width = 884;
    cfg.height = 681;
    cfg.renderer = RendererMode::Classic;
    cfg.vchat_root = tmp.string();
    cfg.config_path = (tmp / "test.ini").string();
    cfg.initial_world = data.parent_path().string();
    cfg.accessibility.ui_scale = scale;
    cfg.muted = true;
    ClientApp app;
    std::string err;
    CHECK(app.init(cfg, &err));
    int count = 0;
    auto** windows = SDL_GetWindows(&count);
    CHECK(windows && count == 1);
    auto* window = windows[0];
    SDL_free(windows);
    for (int width : {884, 1072, 760}) {
        CHECK(SDL_SetWindowSize(window, width, cfg.height));
        CHECK(app.load_world(cfg.initial_world, &err));
        for (int i = 0; i < 4; ++i) CHECK(app.step_frame());
        int w = 0, h = 0;
        std::vector<uint8_t> pixels;
        CHECK(app.renderer()->readback_rgba(pixels, w, h));
        auto pane = ClassicLayout::measure(width, cfg.height, scale).world;
        if (pane.h != h) pane = ClassicLayout::measure(width, cfg.height, scale, 0, true).world;
        CHECK(pane.w == w && pane.h == h);
        // f = pane width, X/Z = 1/4 and (Y-eye)/Z = 1/16.
        const int x = 3*w/4, y = h/2 - w/16;
        const auto rgb = [&](int px) {
            const auto* p = &pixels[4 * (y*w + px)];
            return (p[0] << 16) | (p[1] << 8) | p[2];
        };
        CHECK(rgb(x) != rgb(w/2));
        CHECK(rgb(x - w/16) == rgb(w/2));
        auto click = [&](int px) {
            SDL_Event event{};
            event.button.windowID = SDL_GetWindowID(window);
            event.button.button = SDL_BUTTON_LEFT;
            event.button.x = static_cast<float>(pane.x + px);
            event.button.y = static_cast<float>(pane.y + y);
            event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.down = true;
            if (!SDL_PushEvent(&event)) return false;
            event.type = SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.down = false;
            return SDL_PushEvent(&event) && app.step_frame();
        };
        CHECK(click(x - w/16));
        CHECK(std::abs(app.camera().x) < .01f);
        CHECK(click(x));
        CHECK(std::abs(app.camera().x - 3.f) < .01f);
        std::cout << "  Classic scale " << scale << " pane " << w << "x" << h
                  << " off-axis portal pixel, miss and click passed\n";
    }
    ++g_passed;
}
#endif

void test_sound_graph_and_renderers() {
    const fs::path tmp = fs::temp_directory_path() / "openvchat_client_test_world";
    const std::string world_dir = make_synthetic_world(tmp);

    // 1. Classic renderer
    {
        openvchat::ClientConfig cfg;
        cfg.headless = true;
        cfg.width = 320;
        cfg.height = 240;
        cfg.renderer = openvchat::RendererMode::Classic;
        cfg.initial_world = world_dir;
        openvchat::ClientApp app;
        std::string err;
        CHECK(app.init(cfg, &err));
        CHECK(app.camera().fov_deg == 60.f); // preserve headless framing
        CHECK(app.audio().graph().events.count("BACKGND") == 1);
        CHECK(app.audio().graph().events.at("BACKGND").size() == 2);
        CHECK(app.audio().graph().events.at("BACKGND")[0].loop == true);
        CHECK(app.audio().graph().events.count("COLLIDE") == 1);
        CHECK(app.step_frame(0.016f));

        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        CHECK(app.renderer()->readback_rgba(rgba, w, h));
        CHECK(w == 320 && h == 240);
        const size_t non_bg = count_non_bg_pixels(rgba, app.scene().background_argb());
        std::cout << "  Classic synthetic render: " << non_bg << " non-bg pixels (" << app.renderer()->backend_name() << ")\n";
        CHECK(non_bg > 2000);

        // Switch live to Modern renderer and verify non-bg pixels too
        CHECK(app.switch_renderer(openvchat::RendererMode::Modern, &err));
        CHECK(app.step_frame(0.016f));
        rgba.clear();
        CHECK(app.renderer()->readback_rgba(rgba, w, h));
        const size_t non_bg_mod = count_non_bg_pixels(rgba, app.scene().background_argb());
        std::cout << "  Modern synthetic render:  " << non_bg_mod << " non-bg pixels (" << app.renderer()->backend_name() << ")\n";
        CHECK(non_bg_mod > 2000);

        // Save screenshot and verify PNG header
        const std::string shot = (tmp / "shot.png").string();
        CHECK(app.save_screenshot(shot));
        const auto png = vchat::read_file_bytes(shot);
        CHECK(vchat::png8::has_signature(png.data(), png.size()));
        test_modern_avatar_filter(app, tmp);
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
    g_passed++;
}

void test_agent_bridge() {
    const fs::path tmp = fs::temp_directory_path() / "openvchat_client_agent_test";
    const std::string world_dir = make_synthetic_world(tmp);

    openvchat::ClientConfig cfg;
    cfg.headless = true;
    cfg.width = 160;
    cfg.height = 120;
    cfg.renderer = openvchat::RendererMode::Classic;
    cfg.initial_world = world_dir;
    cfg.agent_port = 0;  // ephemeral
    openvchat::ClientApp app;
    std::string err;
    CHECK(app.init(cfg, &err));
    CHECK(app.agent_bridge().start(0, "tok123"));
    const int port = app.agent_bridge().bound_port();
    CHECK(port > 0);
    CHECK(app.step_frame(0.016f));

    // Pump main thread while HTTP client queries /state, /frame.png, and POST /cmd
    std::atomic<bool> stop_pump{false};
    std::thread pumper([&]() {
        while (!stop_pump.load()) {
            app.step_frame(0.016f);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    // Unauthorized request rejected
    const std::string unauth = http_request(port, "GET /state HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    CHECK(unauth.find("401") != std::string::npos);

    // Authorized /state succeeds
    const std::string st = http_request(
        port, "GET /state HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n\r\n");
    CHECK(st.find("200 OK") != std::string::npos);
    CHECK(st.find("\"world\":\"openvchat_client_agent_test\"") != std::string::npos);

    // Authorized /frame.png returns real PNG
    const std::string fr = http_request(
        port, "GET /frame.png HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n\r\n");
    CHECK(fr.find("200 OK") != std::string::npos);
    CHECK(fr.find("image/png") != std::string::npos);
    const size_t body_pos = fr.find("\r\n\r\n");
    CHECK(body_pos != std::string::npos);
    CHECK(vchat::png8::has_signature(
        reinterpret_cast<const uint8_t*>(fr.data() + body_pos + 4), fr.size() - body_pos - 4));

    // POST /cmd set_camera toggles overview and returns to avatar
    const std::string cam_body = "{\"op\":\"set_camera\",\"mode\":\"overview\"}";
    const std::string cam_req =
        "POST /cmd HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n"
        "Content-Length: " + std::to_string(cam_body.size()) + "\r\n\r\n" + cam_body;
    const std::string cam_resp = http_request(port, cam_req);
    CHECK(cam_resp.find("200 OK") != std::string::npos);
    std::string st_cam;
    for (int tries = 0; tries < 50; ++tries) {
        st_cam = http_request(
            port, "GET /state HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n\r\n");
        if (st_cam.find("\"camera_mode\":\"overview\"") != std::string::npos) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(st_cam.find("\"camera_mode\":\"overview\"") != std::string::npos);

    const std::string av_body = "{\"op\":\"set_camera\",\"mode\":\"avatar\"}";
    const std::string av_req =
        "POST /cmd HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n"
        "Content-Length: " + std::to_string(av_body.size()) + "\r\n\r\n" + av_body;
    CHECK(http_request(port, av_req).find("200 OK") != std::string::npos);
    for (int tries = 0; tries < 50; ++tries) {
        st_cam = http_request(
            port, "GET /state HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n\r\n");
        if (st_cam.find("\"camera_mode\":\"avatar\"") != std::string::npos) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(st_cam.find("\"camera_mode\":\"avatar\"") != std::string::npos);

    // POST /cmd walk moves avatar and clamps against collision wall at z=5
    const std::string body = "{\"op\":\"walk\",\"x\":0,\"z\":10}";
    const std::string cmd_req =
        "POST /cmd HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer tok123\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    const std::string cmd_resp = http_request(port, cmd_req);
    CHECK(cmd_resp.find("200 OK") != std::string::npos);

    stop_pump.store(true);
    pumper.join();
    // Wall at z=5 stopped the walk before z=5!
    CHECK(app.camera().z < 5.0f && app.camera().z > 4.0f);

    std::error_code ec;
    fs::remove_all(tmp, ec);
    g_passed++;
}

void test_shipped_worlds_both_backends() {
    const char* env_root = std::getenv("OPENVCHAT_ORIGINALS");
    if (!env_root || !*env_root) {
        std::cout << "  (OPENVCHAT_ORIGINALS not set; skipping shipped-worlds render sweep)\n";
        return;
    }
    const auto worlds = vchat::worldfolder::find_worlds(env_root);
    CHECK(!worlds.empty());

    openvchat::ClientConfig cfg;
    cfg.headless = true;
    cfg.width = 256;
    cfg.height = 192;
    cfg.vchat_root = env_root;
    cfg.renderer = openvchat::RendererMode::Classic;

    openvchat::ClientApp app;
    std::string err;
    CHECK(app.init(cfg, &err));

    size_t classic_ok = 0, modern_ok = 0, sounds_parsed = 0;
    for (const auto& wp : worlds) {
        CHECK(app.switch_renderer(openvchat::RendererMode::Classic, &err));
        CHECK(app.load_world(wp, &err));
        if (!app.audio().graph().events.empty()) sounds_parsed++;
        CHECK(app.step_frame(0.016f));
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        CHECK(app.renderer()->readback_rgba(rgba, w, h));
        CHECK(w == 256 && h == 192);
        classic_ok++;

        CHECK(app.switch_renderer(openvchat::RendererMode::Modern, &err));
        CHECK(app.step_frame(0.016f));
        rgba.clear();
        CHECK(app.renderer()->readback_rgba(rgba, w, h));
        CHECK(w == 256 && h == 192);
        modern_ok++;
    }

    std::cout << "  OPENVCHAT_ORIGINALS worlds rendered: " << classic_ok
              << " classic, " << modern_ok << " modern (" << app.renderer()->backend_name()
              << "), " << sounds_parsed << " sound.htm graphs parsed\n";
    CHECK(classic_ok == worlds.size() && modern_ok == worlds.size());
    g_passed++;
}

void test_modern_gpu_default() {
    using openvchat::detail::modern_gpu_default;
    CHECK(modern_gpu_default(false, nullptr) == nullptr);
    const char* wine_default = modern_gpu_default(true, nullptr);
    CHECK(wine_default && std::strcmp(wine_default, "vulkan") == 0);
    // Explicit hints, including unavailable drivers, stay under SDL's control.
    CHECK(modern_gpu_default(true, "direct3d12") == nullptr);
    CHECK(modern_gpu_default(true, "disabled") == nullptr);
    CHECK(modern_gpu_default(false, "vulkan") == nullptr);
    g_passed++;
}

void test_accessibility_and_gesture_narration() {
    const fs::path tmp = fs::temp_directory_path() / "openvchat_a11y_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    const fs::path transcript = tmp / "sr_transcript.txt";

    openvchat::AccessibilityManager a11y;
    openvchat::AccessibilitySettings s;
    s.tts_enabled = false;
    s.announce_gestures = true;
    s.announce_arrivals = true;
    s.transcript_path = transcript.string();
    a11y.init(s, /*headless=*/true);

    a11y.announce_world("Lobby", 3);
    a11y.announce_arrival("Alice", true);
    a11y.announce_gesture("Alice", "wave");
    a11y.announce_gesture("Bob", "silly");
    a11y.announce_chat("Alice", "hello everyone");
    a11y.announce_whisper("Bob", "secret note");

    const auto items = a11y.recent(20);
    CHECK(items.size() == 6);
    CHECK(items[0].text.find("Entered world Lobby") != std::string::npos);
    CHECK(items[1].text.find("Alice entered the world") != std::string::npos);
    CHECK(items[2].text == "Alice waves.");
    CHECK(items[3].text == "Bob does something silly.");
    CHECK(items[4].text == "Alice says: hello everyone");
    CHECK(items[5].text == "Whisper from Bob: secret note");

    // Verify transcript file captured all 6 announcements for external screen readers.
    const auto raw = vchat::read_file_bytes(transcript.string());
    const std::string content(raw.begin(), raw.end());
    CHECK(content.find("[gesture] Alice waves.") != std::string::npos);
    CHECK(content.find("[whisper] Whisper from Bob: secret note") != std::string::npos);

    a11y.shutdown();
    fs::remove_all(tmp, ec);
    g_passed++;
}

void test_originals_setup_and_config() {
    // FIPS 180-4 SHA-256 vectors
    CHECK(openvchat::sha256_hex(nullptr, 0) ==
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const uint8_t abc[] = {'a', 'b', 'c'};
    CHECK(openvchat::sha256_hex(abc, sizeof(abc)) ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const fs::path tmp = fs::temp_directory_path() / "openvchat_originals_setup_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path vchat_dir = tmp / "VChat";
    (void)make_synthetic_world(vchat_dir / "Worlds" / "Lobby");
    fs::create_directories(vchat_dir / "Worlds" / "Lobby" / "Sounds");
    vchat::write_file_bytes((vchat_dir / "Worlds" / "Lobby" / "Sounds" / "enter.wav").string(),
                            {'R', 'I', 'F', 'F', 0x24, 0, 0, 0, 'W', 'A', 'V', 'E'});
    fs::create_directories(vchat_dir / "Shared" / "Avatars");
    vchat::write_file_bytes((vchat_dir / "Shared" / "Avatars" / "Default.png").string(),
                            {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0});

    const auto outcome = openvchat::import_vchat_source(vchat_dir.string(), (tmp / "dest").string());
    CHECK(outcome.ok);
    CHECK(outcome.inventory.world_count == 1);
    CHECK(outcome.inventory.avatar_count >= 1);
    CHECK(outcome.inventory.texture_count >= 1);
    CHECK(outcome.inventory.sound_count >= 1);

    // Config save_ini creates parent dirs and round-trips vchat_root + vchat_binaries_dir
    const fs::path ini_path = tmp / "nested_cfg" / "openvchat.ini";
    openvchat::ClientConfig cfg;
    cfg.vchat_root = outcome.vchat_root;
    cfg.vchat_binaries_dir = outcome.binaries_dir;
    cfg.classic_transcript_height = 137;
    CHECK(cfg.save_ini(ini_path.string()));

    openvchat::ClientConfig loaded;
    CHECK(loaded.load_ini(ini_path.string()));
    CHECK(loaded.vchat_root == outcome.vchat_root);
    CHECK(loaded.vchat_binaries_dir == outcome.binaries_dir);
    CHECK(loaded.classic_transcript_height == 137);

    fs::remove_all(tmp, ec);
    g_passed++;
}

} // namespace

int main() {
    test_modern_gpu_default();
    test_sound_graph_and_renderers();
    test_agent_bridge();
    test_accessibility_and_gesture_narration();
    test_originals_setup_and_config();
    test_shipped_worlds_both_backends();
#ifdef OPENVCHAT_HAS_IMGUI
    test_classic_projection(1.f);
    test_classic_projection(1.5f);
#endif

    std::cout << "client_e2e tests: " << g_passed << " suites passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
