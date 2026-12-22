// OpenVChat libvchat — Comprehensive unit + OPENVCHAT_ORIGINALS test suite.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/vchat.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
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
#define CHECK_EQ(a, b) do { \
    auto _va = (a); auto _vb = (b); \
    if (!(_va == _vb)) { fail(#a " == " #b, __FILE__, __LINE__); return; } \
} while (0)

#define CHECK_THROWS(stmt) do { \
    bool _threw = false; \
    try { stmt; } catch (const vchat::FormatError&) { _threw = true; } \
    if (!_threw) { fail("expected FormatError: " #stmt, __FILE__, __LINE__); return; } \
} while (0)

std::vector<uint8_t> from_hex(const std::string& hex) {
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        auto nibble = [](char c) -> uint8_t {
            if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
            if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + c - 'a');
            if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + c - 'A');
            return 0;
        };
        out.push_back(static_cast<uint8_t>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
    }
    return out;
}

vchat::wdb::World sample_world() {
    using namespace vchat::wdb;
    Mesh mesh;
    mesh.vertices = {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
        {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}
    };
    mesh.normals = {{0.0f, 0.0f, -1.0f}};
    mesh.faces = {
        Face{{0, 1, 2}, {0, 0, 0}, 0, kWrapU},
        Face{{0, 2, 3}, {0, 0, 0}, 1, static_cast<uint8_t>(kWrapU | kWrapV)}
    };
    mesh.quality = kQualityGouraud;
    mesh.uvs = {{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};
    mesh.vertex_colours = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    Surface s0;
    s0.texture = "floor.gif";
    Surface s1;
    s1.colour = 0xFF336699u;
    s1.material_flag = 1;
    s1.material_unused = 0.5f;
    s1.specular_power = 12.0f;
    mesh.surfaces = {s0, s1};

    Light lamp;
    lamp.type = kLightPoint;
    lamp.colour = 0xFFFFEEDDu;
    lamp.linear = 0.1f;
    lamp.padding = {0xCD, 0xCC};

    Frame spinner;
    spinner.name = "SPIN0100";
    spinner.rotation_axis = {0.0f, 1.0f, 0.0f};
    spinner.rotation_angle = 0.1745f;
    spinner.meshes = {mesh};

    Frame av;
    av.name = "avatar";

    Frame cam;
    cam.name = "camera1";
    cam.lights = {lamp};

    World world;
    world.background = 0xFF102030u;
    world.walls = {Wall{-5.0, -5.0, 5.0, -5.0}, Wall{5.0, -5.0, 5.0, 5.0}};
    world.top = 9.5;
    world.bottom = -1.25;
    world.root.children = {av, cam, spinner};
    return world;
}

void test_wdb() {
    using namespace vchat::wdb;
    const auto data = sample_world().to_bytes();
    const auto again = read(data);
    CHECK_EQ(again.to_bytes(), data);
    CHECK_EQ(again.walls.size(), size_t(2));
    CHECK_EQ(again.walls[1], (Wall{5.0, -5.0, 5.0, 5.0}));
    const Frame* sp = again.find("spin0100");
    CHECK(sp != nullptr);
    CHECK_EQ(sp->meshes[0].faces[1].flags, uint8_t(3));
    CHECK_EQ(again.textures(), std::vector<std::string>({"floor.gif"}));
    CHECK(again.problems().empty());

    // Header layout check
    CHECK_EQ(std::memcmp(data.data(), "WDBV", 4), 0);
    vchat::BinaryReader hr(data);
    (void)hr.take(4);
    CHECK_EQ(hr.u32(), uint32_t(4));
    CHECK_EQ(hr.u32(), uint32_t(0xFF102030u));
    CHECK_EQ(hr.u16(), uint16_t(2));

    // Light padding preservation
    const Frame* cam = again.find("camera1");
    CHECK(cam != nullptr);
    CHECK_EQ(cam->lights[0].padding[0], uint8_t(0xCD));
    CHECK_EQ(cam->lights[0].padding[1], uint8_t(0xCC));

    // Signaling NaN raw bit pattern preservation
    auto nan_world = sample_world();
    nan_world.root.velocity[0] = vchat::F32::from_bits(0x7F800001u);
    const auto nan_bytes = nan_world.to_bytes();
    const auto nan_back = read(nan_bytes);
    CHECK_EQ(nan_back.root.velocity[0].bits, uint32_t(0x7F800001u));
    CHECK_EQ(nan_back.to_bytes(), nan_bytes);

    // Reject bad files
    auto bad_stamp = data; bad_stamp[3] = 'X';
    CHECK_THROWS(read(bad_stamp));
    auto bad_ver = data; bad_ver[4] = 3;
    CHECK_THROWS(read(bad_ver));
    auto extra_byte = data; extra_byte.push_back(0);
    CHECK_THROWS(read(extra_byte));
    auto trunc = data; trunc.pop_back();
    CHECK_THROWS(read(trunc));

    // Problems check
    auto broken = sample_world();
    auto* bsp = broken.find("spin0100");
    bsp->meshes[0].faces[0].surface = 7;
    bsp->meshes[0].uvs.pop_back();
    const auto probs = broken.problems();
    CHECK(probs.size() >= 2);

    // Face data limit
    Mesh big;
    big.vertices.assign(3, {0.0f, 0.0f, 0.0f});
    big.uvs.assign(3, {0.0f, 0.0f});
    big.vertex_colours.assign(3, 0);
    big.surfaces.push_back(Surface{});
    big.faces.assign(9000, Face{{0, 1, 2}, {}, 0, 0});
    World bigw;
    bigw.root.meshes.push_back(big);
    CHECK_THROWS(bigw.to_bytes());
    g_passed++;
}

void test_vwp() {
    using namespace vchat::vwp;
    const std::string payload_str = "OpenVChat test payload: not a real PNG.";
    const std::vector<uint8_t> payload(payload_str.begin(), payload_str.end());
    const auto original = from_hex(
        "01b7a15359f24eaab22ab4ef5578616069a964297a4a4fb13a3b49388a48b51948e32e16ca3f0d15b85e39ddb6474aaa0c");

    // key_from_tick(1) == [42, 180, 239, 85, 120]
    const auto k1 = key_from_tick(1);
    CHECK_EQ(k1, (Key{42, 180, 239, 85, 120}));

    // Matches original vchathlp.dll byte-for-byte
    const auto encoded = encode(payload, "pw", k1);
    CHECK_EQ(encoded, original);

    // Decode & signature
    const auto dec = decode(original, "pw");
    CHECK_EQ(dec.png, payload);
    CHECK_EQ(dec.password, std::string("pw"));
    CHECK_EQ(read_password(original), std::string("pw"));
    CHECK_EQ(signature(original), uint16_t(0x19DEu));

    // Round-trip & layout
    std::vector<uint8_t> big(256 * 40);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i & 0xFFu);
    const Key k2{5, 6, 7, 8, 9};
    const auto enc2 = encode(big, "Secret-123", k2);
    CHECK_EQ(enc2[0], uint8_t(1));
    CHECK_EQ(enc2.size(), big.size() + 1 + 7 + 10);
    for (size_t i = 0; i < 5; ++i) {
        CHECK_EQ(enc2[enc2.size() / 5 + i], k2[i]);
    }
    const auto dec2 = decode(enc2);
    CHECK_EQ(dec2.png, big);
    CHECK_EQ(dec2.password, std::string("Secret-123"));
    CHECK(is_private_avatar(enc2));

    // Wrong password & validation rules
    CHECK_THROWS(decode(original, "nope"));
    CHECK_THROWS(encode(payload, ""));
    CHECK_THROWS(encode(payload, std::string(65, 'x')));
    CHECK_THROWS(encode(payload, "has space"));
    std::vector<uint8_t> img200(200, 0);
    CHECK_EQ(decode(encode(img200, "has space", std::nullopt, true)).password, std::string("has space"));
    CHECK_EQ(decode(encode(img200, std::string(64, 'x'))).password, std::string(64, 'x'));
    std::vector<uint8_t> tiny = {'t', 'i', 'n', 'y'};
    CHECK_THROWS(encode(tiny, std::string(64, 'x')));

    std::vector<uint8_t> png_hdr(108, 0);
    std::memcpy(png_hdr.data(), vchat::png8::kSignature, 8);
    CHECK(!is_private_avatar(png_hdr));
    g_passed++;
}

void test_avatar_and_png() {
    using namespace vchat::avatar;
    using namespace vchat::png8;

    std::vector<RGB> pal = {{0, 255, 0}, {0, 0, 0}, {255, 255, 255}};
    for (int i = 0; i < 253; ++i) {
        pal.push_back(RGB{static_cast<uint8_t>(i), static_cast<uint8_t>(i), static_cast<uint8_t>(i)});
    }
    std::vector<IndexedImage> frames;
    for (uint32_t n = 0; n < kFrameCount; ++n) {
        IndexedImage f;
        f.width = kFrameSize;
        f.height = kFrameSize;
        f.palette = pal;
        f.pixels.assign(kFrameSize * kFrameSize, 0);
        for (uint32_t i = n * 100; i < n * 100 + 50; ++i) {
            f.pixels[i] = static_cast<uint8_t>(1 + (n % 2));
        }
        frames.push_back(std::move(f));
    }

    auto av = from_frames(frames);
    CHECK_EQ(av.image.width, kWidth);
    CHECK_EQ(av.image.height, kHeight);
    CHECK(av.problems().empty());

    const auto png_bytes = to_png(av);
    const auto back = vchat::avatar::read(png_bytes);
    CHECK_EQ(back.image.pixels, av.image.pixels);
    CHECK_EQ(back.image.palette, av.image.palette);
    CHECK_EQ(back.transparent_indices(), std::vector<uint8_t>({0}));

    // Private avatar strip round-trip
    const auto vwp_bytes = to_vwp(av, "pw");
    const auto priv_back = vchat::avatar::read(vwp_bytes, "pw");
    CHECK_EQ(priv_back.image.pixels, av.image.pixels);
    CHECK(priv_back.password.has_value());
    CHECK_EQ(*priv_back.password, std::string("pw"));

    // Gesture table (exact 544 bytes matching vchat20.exe / AvaWiz2.exe)
    const auto& gest = gestures();
    CHECK_EQ(gest.size(), size_t(12));
    const auto tbytes = timeline_bytes();
    CHECK_EQ(tbytes.size(), size_t(544));
    vchat::BinaryReader tr(tbytes);
    CHECK_EQ(tr.u32(), uint32_t(1));
    CHECK_EQ(tr.u32(), uint32_t(17));
    CHECK_EQ(tr.u32(), uint32_t(1000));
    CHECK_EQ(tr.u32(), uint32_t(19));
    CHECK_EQ(tr.u32(), uint32_t(0));
    CHECK_EQ(tr.u32(), uint32_t(0));

    const auto& wave = gest[3];
    CHECK_EQ(wave.frame_at(0), FRONT);
    CHECK_EQ(wave.frame_at(250), WAVE_A);
    CHECK_EQ(wave.frame_at(600), WAVE_B);
    CHECK_EQ(wave.frame_at(1200), WAVE_A);
    CHECK_EQ(wave.frame_at(1700), WAVE_B);
    CHECK_EQ(wave.frame_at(2000), FRONT);
    for (const auto& g : gest) {
        CHECK_EQ(g.steps.back().frame, FRONT);
    }

    // Reject non-indexed PNG in png8::read
    IndexedImage small;
    small.width = 2; small.height = 2;
    small.pixels.assign(4, 0);
    small.palette = {{0, 0, 0}};
    auto raw_png = vchat::png8::write(small);
    // Flip colour type byte to 2 (RGB) and expect bad CRC or rejected colour type
    raw_png[25] = 2;
    CHECK_THROWS(vchat::png8::read(raw_png));

    g_passed++;
}

void test_palette() {
    using namespace vchat::palette;
    Palette pal;
    pal.colours.resize(kEntries);
    for (size_t i = 0; i < kEntries; ++i) {
        pal.colours[i] = vchat::png8::RGB{
            static_cast<uint8_t>(i),
            static_cast<uint8_t>(255 - i),
            static_cast<uint8_t>(i / 2)
        };
    }
    pal.trailing.assign(40, 0);
    pal.trailing[0] = 'o'; pal.trailing[1] = 'f'; pal.trailing[2] = 'f'; pal.trailing[3] = 'l';

    const auto data = pal.to_bytes();
    CHECK(!client_problem(data).has_value());
    CHECK_EQ(read(data).to_bytes(), data);

    // Reject invalid version / entry count / JASC
    auto bad_ver = data; bad_ver[20] = 0; bad_ver[21] = 1;
    CHECK(client_problem(bad_ver).has_value());
    auto bad_cnt = data; bad_cnt[22] = 1; bad_cnt[23] = 0;
    CHECK(client_problem(bad_cnt).has_value());
    const std::string jasc = "JASC-PAL\r\n0100\r\n256\r\n";
    CHECK(client_problem(reinterpret_cast<const uint8_t*>(jasc.data()), jasc.size()).has_value());

    Palette short_pal;
    short_pal.colours.assign(16, {0, 0, 0});
    CHECK_THROWS(short_pal.to_bytes());
    g_passed++;
}

void test_hotlinks() {
    using namespace vchat::hotlinks;
    const std::string text =
        "\"Door01\",VCHAT,irc.example.org,#V-ChatLobby,\"Back to the lobby, please\",1,0,1,10000\r\n"
        "sign_a,URL,http://example.org/v-chat,\"A page, with commas, in quotes\"\r\n"
        "portal02 , VCHAT , irc.example.org , #Garden , Garden , 0 , 1 , 1 , 25 , 1,2,3,0,0,1\r\n";

    const auto links = read(text);
    CHECK_EQ(links.size(), size_t(3));
    CHECK_EQ(links[0].object, std::string("door01"));
    CHECK_EQ(links[0].kind, std::string("VCHAT"));
    CHECK_EQ(links[0].channel, std::string("#V-ChatLobby"));
    CHECK_EQ(links[0].description, std::string("Back to the lobby, please"));
    CHECK(links[0].editable && !links[0].walk_in && links[0].enabled);
    CHECK_EQ(links[0].reach, 10000.0);

    CHECK_EQ(links[1].kind, std::string("URL"));
    CHECK_EQ(links[1].address, std::string("http://example.org/v-chat"));
    CHECK_EQ(links[1].description, std::string("A page, with commas, in quotes"));

    CHECK(links[2].destination.has_value());
    CHECK_EQ((*links[2].destination)[0], 1.0);
    CHECK_EQ((*links[2].destination)[5], 1.0);

    // Round-trip
    CHECK_EQ(read(write(links)), links);

    // Whole file fails like V-Chat client
    CHECK_THROWS(read(text + "door,MSN,x,y\r\n"));
    CHECK_THROWS(read(text + "\r\n"));
    CHECK_THROWS(read(text + "door,\"VCHAT,server\r\n"));

    // Writer rejects invalid fields
    Hotlink bad_portal;
    bad_portal.object = "x"; bad_portal.kind = kPortal; bad_portal.channel = "#a";
    CHECK_THROWS(format_line(bad_portal));
    Hotlink bad_quote;
    bad_quote.object = "x"; bad_quote.description = "say \"hi\"";
    CHECK_THROWS(format_line(bad_quote));
    g_passed++;
}

void test_gif() {
    using namespace vchat::gif;
    using namespace vchat::png8;
    IndexedImage img;
    img.width = 16;
    img.height = 12;
    img.palette = {{0, 255, 0}, {255, 0, 0}, {0, 0, 255}, {255, 255, 255}};
    img.pixels.resize(img.width * img.height);
    for (size_t i = 0; i < img.pixels.size(); ++i) {
        img.pixels[i] = static_cast<uint8_t>((i * 7 + i / 16) % 4);
    }
    const auto bytes = vchat::gif::write(img);
    const auto back = vchat::gif::read(bytes);
    CHECK_EQ(back.image.width, img.width);
    CHECK_EQ(back.image.height, img.height);
    CHECK_EQ(back.image.pixels, img.pixels);
    CHECK_EQ(back.image.palette, img.palette);
    CHECK(!back.transparent.has_value());
    const auto rgba = back.to_rgba_vchat();
    CHECK_EQ(rgba.size(), size_t(img.width * img.height * 4));
    // Pixel 0 has index 0 = pure green -> alpha 0
    CHECK_EQ(rgba[3], uint8_t(0));
    g_passed++;
}

void test_chatproto() {
    using namespace vchat::chatproto;

    // Place encode/decode + CTCP round-trip
    Place p{12.5f, 1.75f, -3.25f, 64};
    const auto raw_p = encode_place(p);
    CHECK_EQ(raw_p.size(), size_t(17));
    const auto wire = ctcp(kCtcpTag, raw_p);
    const auto split = split_ctcp(wire);
    CHECK(split.has_value());
    CHECK_EQ(split->tag, std::string("X-VCHAT"));
    CHECK_EQ(split->data, raw_p);
    const auto msg = decode(split->data);
    CHECK(msg.has_value());
    CHECK(std::holds_alternative<Place>(*msg));
    const auto& p2 = std::get<Place>(*msg);
    CHECK_EQ(p2.x, p.x);
    CHECK_EQ(p2.y, p.y);
    CHECK_EQ(p2.z, p.z);
    CHECK_EQ(p2.heading, p.heading);

    // Bad checksum rejected
    auto bad_p = raw_p;
    bad_p[3] ^= 1;
    CHECK(!decode(bad_p).has_value());

    // Public avatar
    AvatarNote pub{"Duggan.png", 0x0100007Fu, 0, false};
    const auto raw_pub = encode_avatar(pub);
    const auto dpub = decode(raw_pub);
    CHECK(dpub.has_value() && std::holds_alternative<AvatarNote>(*dpub));
    CHECK_EQ(std::get<AvatarNote>(*dpub).file, std::string("Duggan.png"));
    CHECK_EQ(std::get<AvatarNote>(*dpub).address, uint32_t(0x0100007Fu));
    CHECK(!std::get<AvatarNote>(*dpub).is_private);

    // Private avatar round-trip
    AvatarNote priv{"Secret.vwp", 0, 0x19DEu, true};
    const auto raw_priv = encode_avatar(priv, "Vespera", "#V-ChatLobby", std::array<uint8_t, 2>{42, 99});
    const auto dpriv = decode(raw_priv, "Vespera", "#V-ChatLobby");
    CHECK(dpriv.has_value() && std::holds_alternative<AvatarNote>(*dpriv));
    CHECK_EQ(std::get<AvatarNote>(*dpriv).file, std::string("Secret.vwp"));
    CHECK_EQ(std::get<AvatarNote>(*dpriv).extra, uint16_t(0x19DEu));
    CHECK(std::get<AvatarNote>(*dpriv).is_private);

    // Without nick/channel, returns empty private note
    const auto dpriv_anon = decode(raw_priv);
    CHECK(dpriv_anon.has_value() && std::get<AvatarNote>(*dpriv_anon).is_private);
    CHECK(std::get<AvatarNote>(*dpriv_anon).file.empty());

    // CTCP quoting edge bytes: NUL, 0x01, LF, CR, 0x10, backslash
    const std::vector<uint8_t> tricky = {0x00, 0x01, 0x0A, 0x0D, 0x10, '\\', 'A', 0xFF};
    CHECK_EQ(unquote(quote(tricky)), tricky);

    // Gestures & topic world
    CHECK_EQ(gesture_action("wave").value(), std::string("waves"));
    CHECK_EQ(gesture_action("does something silly").value(), std::string("does something silly"));
    CHECK(!gesture_action("dances").has_value());

    CHECK_EQ(topic_world("Welcome! v:{-a Lobby}").value(), std::string("Lobby"));
    CHECK_EQ(topic_world("v:{-a Gallery -c}").value(), std::string("Gallery"));
    CHECK_EQ(topic_world("Welcome to Lobby v:{-a http://msvchat.github.io/vchat/worlds/lobby/world.adf}").value(),
             std::string("lobby"));
    CHECK_EQ(topic_world("v:{-a http://127.0.0.1:18899/Lobby/world.adf -c}").value(), std::string("Lobby"));
    CHECK(!topic_world("Plain chat channel").has_value());

    // Live-captured wire packets from real 1998 Microsoft vchat20.exe (2.0.0.220)
    {
        const std::vector<uint8_t> stock_av_wire = {
            0x01, 'X','-','V','C','H','A','T',' ',
            '\\','a','\\','a','U','%','\\','a',0xE0,0xA8,0xC0,
            'C','L','U','C','K','.','P','N','G',0x10,'0',0x10,'0',0x10,'0', 0x01
        };
        const auto sp = split_ctcp(stock_av_wire);
        CHECK(sp.has_value() && sp->tag == "X-VCHAT");
        const auto dec = decode(sp->data);
        CHECK(dec.has_value() && std::holds_alternative<AvatarNote>(*dec));
        const auto& av = std::get<AvatarNote>(*dec);
        CHECK_EQ(av.file, std::string("CLUCK.PNG"));
        CHECK_EQ(av.extra, uint16_t(0));
        CHECK(!av.is_private);

        const std::vector<uint8_t> stock_pl_wire = {
            0x01, 'X','-','V','C','H','A','T',' ',
            0x10,'0','\\','a','U',' ','X','n',0x1C,0xC1,'X','9',0xF4,0xBF,
            0x10,'n',0x88,'m',0xC0,'$', 0x01
        };
        const auto spp = split_ctcp(stock_pl_wire);
        CHECK(spp.has_value() && spp->tag == "X-VCHAT");
        const auto decp = decode(spp->data);
        CHECK(decp.has_value() && std::holds_alternative<Place>(*decp));
        const auto& pl = std::get<Place>(*decp);
        CHECK(std::abs(pl.x - (-9.776939f)) < 1e-3f);
        CHECK(std::abs(pl.y - (-1.907999f)) < 1e-3f);
        CHECK(std::abs(pl.z - (-3.711428f)) < 1e-3f);
        CHECK_EQ(pl.heading, uint8_t(36));
    }

    // Bearing / heading
    CHECK_EQ(heading_from_bearing(0.0), uint8_t(64));
    CHECK_EQ(heading_from_bearing(90.0), uint8_t(0));
    CHECK_EQ(heading_from_bearing(180.0), uint8_t(192));
    CHECK_EQ(heading_from_bearing(270.0), uint8_t(128));

    // Worlds with names in other languages, as web addresses write them
    CHECK_EQ(topic_world("v:{-a http://example.org/worlds/%D0%9B%D0%BE%D0%B1%D0%B1%D0%B8/world.adf}").value_or(""), "Лобби");
    CHECK_EQ(topic_world("v:{-a http://example.org/worlds/%CB%EE%E1%E1%E8/world.adf}").value_or(""), "Лобби");
    CHECK_EQ(topic_world("v:{-a http://example.org/worlds/..%2F..%2Fetc/world.adf}").value_or(""), "..%2F..%2Fetc");
    CHECK_EQ(topic_world("v:{-a http://example.org/worlds/100%/world.adf}").value_or(""), "100%");
    g_passed++;
}

void test_letters() {
    using namespace vchat::letters;
    std::ifstream file(LETTERS_FILE, std::ios::binary);
    CHECK(file.is_open());
    int cases = 0;
    for (std::string line; std::getline(file, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string what, hex, text;
        int page = 0, around = 0;
        in >> what;
        if (what == "read") in >> page >> around;
        in >> hex;
        std::getline(in >> std::ws, text);
        const auto raw = from_hex(hex);
        const std::string bytes(raw.begin(), raw.end());
        const std::string got = what == "read" ? read(bytes, page, around != 0) : write(text);
        if (got != (what == "read" ? text : bytes)) fail(line.c_str(), LETTERS_FILE, 0, "got " + got);
        if (what == "write" && read(bytes) != text) fail(line.c_str(), LETTERS_FILE, 0, "reads as " + read(bytes));
        ++cases;
    }
    CHECK(cases > 60);
    // Every byte is something in every alphabet, and goes back to itself.
    for (const int page : {874, 1250, 1251, 1252, 1253, 1254, 1255, 1256, 1257, 1258}) {
        std::string all;
        for (int b = 1; b < 256; ++b) all.push_back(static_cast<char>(b));
        CHECK(known(page));
        CHECK_EQ(encode(decode(all, page), page).value_or(""), all);
    }
    CHECK(!known(1259) && !encode("a", 1259).has_value());
    CHECK(!encode("Привет", kWestern).has_value());
    CHECK(!encode("\xFF", kWestern).has_value());
    g_passed++;
}

void test_worldfolder_and_rgba() {
    using namespace vchat::worldfolder;

    // parse_anim_name
    const auto a1 = parse_anim_name("ANIM0410");
    CHECK(a1.has_value());
    CHECK_EQ(a1->frames, 4);
    CHECK(std::abs(a1->seconds_per_frame - 0.10) < 1e-6);
    CHECK(!parse_anim_name("floor").has_value());

    // Segment crossing & compass bearings
    const auto hit = segment_crosses(0.0, 0.0, 10.0, 0.0, 5.0, -5.0, 5.0, 5.0);
    CHECK(hit.has_value());
    CHECK(std::abs(*hit - 0.5) < 1e-6);
    CHECK(!segment_crosses(0.0, 0.0, 4.0, 0.0, 5.0, -5.0, 5.0, 5.0).has_value());
    CHECK_EQ(std::string(compass_from_bearing(bearing_from_dir(0.0, 1.0))), std::string("north"));
    CHECK_EQ(std::string(compass_from_bearing(bearing_from_dir(1.0, 0.0))), std::string("east"));

    // Create a temporary world folder on disk and verify WorldFolder + clip_move + entry_viewpoint
    const fs::path tmp = fs::temp_directory_path() / "openvchat_libvchat_wf_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp / "Data", ec);
    sample_world().save((tmp / "Data" / "world.wdb").string());
    vchat::hotlinks::save({vchat::hotlinks::Hotlink{
        "portal01", vchat::hotlinks::kPortal, "", "127.0.0.1", "#Lobby", "To Lobby", false, true, true, 100.0, std::nullopt
    }}, (tmp / "Data" / "hotlinks.txt").string());

    WorldFolder wf(tmp.string());
    CHECK_EQ(wf.links().size(), size_t(1));
    const auto ep = wf.entry_viewpoint();
    CHECK_EQ(ep.x, 0.0);
    CHECK_EQ(ep.z, 0.0);
    // Wall at x=5, z=-5..5 blocks move from (0, 0) to (10, 0)
    const auto mv = wf.clip_move(0.0, 0.0, 10.0, 0.0);
    CHECK(mv.blocked);
    CHECK(mv.x < 5.0 && mv.x > 4.0);
    CHECK_EQ(wf.clamp_y(100.0), 9.5);
    CHECK_EQ(wf.clamp_y(-100.0), -1.25);

    // read_rgba on an indexed PNG
    vchat::png8::IndexedImage idx;
    idx.width = 2; idx.height = 1;
    idx.palette = {{255, 0, 0}, {0, 0, 255}};
    idx.pixels = {0, 1};
    const auto rgba = vchat::png8::read_rgba(vchat::png8::write(idx));
    CHECK_EQ(rgba.width, uint32_t(2));
    CHECK_EQ(rgba.height, uint32_t(1));
    CHECK_EQ(rgba.rgba[0], uint8_t(255));
    CHECK_EQ(rgba.rgba[2], uint8_t(0));
    CHECK_EQ(rgba.rgba[3], uint8_t(255));
    CHECK_EQ(rgba.rgba[6], uint8_t(255));

    fs::remove_all(tmp, ec);
    g_passed++;
}

// Files made to hurt the reader: each one must be refused, not crash it or eat the memory.
void test_hostile_files() {
    auto be32 = [](std::vector<uint8_t>& out, uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
    };
    // A PNG that ends inside a chunk header, whose length says to read far past the end.
    {
        vchat::png8::IndexedImage tiny;
        tiny.width = tiny.height = 1;
        tiny.pixels = {0};
        tiny.palette = {{0, 255, 0}};
        const auto good = vchat::png8::write(tiny);
        for (size_t keep = 8; keep < good.size(); ++keep) {
            std::vector<uint8_t> cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(keep));
            CHECK_THROWS(vchat::png8::read(cut));
            CHECK_THROWS(vchat::png8::read_rgba(cut));
        }
        std::vector<uint8_t> bad(good.begin(), good.begin() + 33);   // the signature and IHDR
        be32(bad, 0x7FFFFFF0u);
        bad.insert(bad.end(), {'I', 'D', 'A', 'T'});
        CHECK_THROWS(vchat::png8::read(bad));
    }
    // Pictures that claim to be enormous.
    {
        const std::vector<uint8_t> gif = {
            'G', 'I', 'F', '8', '9', 'a', 0xFF, 0xFF, 0xFF, 0xFF, 0x80, 0, 0, 0, 0, 0, 255, 255, 255,
            0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x44, 1, 0, 0x3B};
        CHECK_THROWS(vchat::gif::read(gif));
        CHECK_THROWS(vchat::check_picture_size(65535, 65535));
        CHECK_THROWS(vchat::check_picture_size(0xFFFFFFFFu, 0xFFFFFFFFu));
        vchat::check_picture_size(8192, 8192);
    }
    // A GIF whose picture is empty.
    {
        const std::vector<uint8_t> gif = {
            'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 0, 0, 0, 255, 255, 255,
            0x2C, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 2, 0, 0x3B};
        const auto g = vchat::gif::read(gif);
        CHECK_EQ(g.image.pixels.size(), size_t(1));
    }
    // Frames nested without end, and one level inside the limit.
    {
        auto nested = [](int depth) {
            vchat::wdb::World w = sample_world();
            w.root = vchat::wdb::Frame{};
            vchat::wdb::Frame* at = &w.root;
            for (int i = 1; i < depth; ++i) {
                at->children.resize(1);
                at = &at->children[0];
            }
            return w.to_bytes();
        };
        (void)vchat::wdb::read(nested(vchat::kMaxFrameDepth));
        CHECK_THROWS(vchat::wdb::read(nested(vchat::kMaxFrameDepth + 1)));
    }
    g_passed++;
}

void test_originals_if_set() {
    const char* env_root = std::getenv("OPENVCHAT_ORIGINALS");
    if (!env_root || !*env_root) {
        std::cout << "  (OPENVCHAT_ORIGINALS not set; skipping shipped-files corpus tests)\n";
        return;
    }
    const fs::path root(env_root);
    size_t wdb_count = 0, avatar_count = 0, pal_count = 0, hotlink_count = 0, gif_count = 0;
    size_t timeline_checks = 0;
    const auto expected_timeline = vchat::avatar::timeline_bytes();

    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::follow_directory_symlink)) {
        if (!entry.is_regular_file()) continue;
        const std::string p = entry.path().string();
        const std::string name = vchat::ascii_lower(entry.path().filename().string());
        const std::string lowp = vchat::ascii_lower(p);

        if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".wdb") == 0) {
            const auto orig = vchat::read_file_bytes(p);
            const auto world = vchat::wdb::read(orig);
            CHECK_EQ(world.to_bytes(), orig);
            CHECK(world.problems().empty());
            wdb_count++;
        } else if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".png") == 0 &&
                   lowp.find("avatar") != std::string::npos) {
            const auto av = vchat::avatar::load(p);
            CHECK(av.problems().empty());
            const auto back = vchat::png8::read(vchat::avatar::to_png(av));
            CHECK_EQ(back.pixels, av.image.pixels);
            CHECK_EQ(back.palette, av.image.palette);
            avatar_count++;
        } else if (name == "world.pal") {
            const auto orig = vchat::read_file_bytes(p);
            if (!vchat::palette::client_problem(orig).has_value()) {
                const auto pal = vchat::palette::read(orig);
                CHECK_EQ(pal.to_bytes(), orig);
                pal_count++;
            }
        } else if (name == "hotlinks.txt") {
            const auto links = vchat::hotlinks::load(p);
            const auto back = vchat::hotlinks::read(vchat::hotlinks::write(links));
            CHECK_EQ(back, links);
            hotlink_count++;
        } else if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".gif") == 0) {
            const auto g = vchat::gif::load(p);
            CHECK(g.image.width > 0 && g.image.height > 0);
            const auto back = vchat::gif::read(vchat::gif::write(g.image));
            CHECK_EQ(back.image.pixels, g.image.pixels);
            gif_count++;
        } else if (name == "vchat20.exe") {
            const auto orig = vchat::read_file_bytes(p);
            if (orig.size() >= 0x6EA60 + expected_timeline.size()) {
                if (std::memcmp(orig.data() + 0x6EA60, expected_timeline.data(), expected_timeline.size()) == 0) {
                    timeline_checks++;
                }
            }
        } else if (name == "avawiz2.exe") {
            const auto orig = vchat::read_file_bytes(p);
            if (orig.size() >= 0x11B88 + expected_timeline.size()) {
                if (std::memcmp(orig.data() + 0x11B88, expected_timeline.data(), expected_timeline.size()) == 0) {
                    timeline_checks++;
                }
            }
        }
    }

    std::cout << "  OPENVCHAT_ORIGINALS verified: "
              << wdb_count << " .wdb, "
              << avatar_count << " avatars, "
              << pal_count << " palettes, "
              << hotlink_count << " hotlinks, "
              << gif_count << " gifs, "
              << timeline_checks << " binary gesture tables\n";
    CHECK(wdb_count > 0 || avatar_count > 0);
    g_passed++;
}

} // namespace

int main() {
    test_wdb();
    test_vwp();
    test_avatar_and_png();
    test_palette();
    test_hotlinks();
    test_gif();
    test_chatproto();
    test_letters();
    test_worldfolder_and_rgba();
    test_hostile_files();
    test_originals_if_set();

    std::cout << "libvchat tests: " << g_passed << " suites passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
