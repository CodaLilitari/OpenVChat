// OpenVChat libvchat — World folder discovery, transforms, bounds, viewpoints, and collisions.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "vchat/worldfolder.hpp"

#include "vchat/letters.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>

namespace fs = std::filesystem;

namespace vchat::worldfolder {

namespace {

constexpr double kPi = 3.14159265358979323846;

const char* kCompassPoints[8] = {
    "north", "north-east", "east", "south-east",
    "south", "south-west", "west", "north-west"
};

std::array<double, 16> f32_mat_to_d(const wdb::Mat4& m) {
    std::array<double, 16> out{};
    for (size_t i = 0; i < 16; ++i) {
        out[i] = static_cast<double>(m[i].value());
    }
    return out;
}

} // namespace

std::optional<std::string> find_child_ci(const std::string& dir, const std::string& name) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return std::nullopt;
    }
    const std::string target = letters::lower(name);
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (letters::lower(entry.path().filename().string()) == target) {
            return entry.path().string();
        }
    }
    return std::nullopt;
}

WorldPaths resolve(const std::string& path_in) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(path_in), ec);
    if (ec) p = fs::absolute(fs::path(path_in), ec);

    fs::path data;
    fs::path wdb_path;
    if (fs::is_regular_file(p, ec)) {
        data = p.parent_path();
        wdb_path = p;
    } else if (fs::is_directory(p, ec)) {
        if (auto d = find_child_ci(p.string(), "Data")) {
            if (auto w = find_child_ci(*d, "world.wdb")) {
                data = fs::path(*d);
                wdb_path = fs::path(*w);
            }
        }
        if (wdb_path.empty()) {
            if (auto w = find_child_ci(p.string(), "world.wdb")) {
                data = p;
                wdb_path = fs::path(*w);
            }
        }
    }
    if (wdb_path.empty()) {
        throw FormatError("no world.wdb in " + path_in);
    }
    fs::path folder = (ascii_lower(data.filename().string()) == "data") ? data.parent_path() : data;
    return WorldPaths{folder.string(), data.string(), wdb_path.string()};
}

std::vector<std::string> find_worlds(const std::string& root, size_t limit) {
    std::vector<std::string> found;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        return found;
    }
    // Collect directories deterministically (sorted).
    std::vector<fs::path> stack{fs::path(root)};
    while (!stack.empty() && found.size() < limit) {
        fs::path cur = stack.back();
        stack.pop_back();
        std::vector<fs::path> subdirs;
        bool has_wdb = false;
        for (const auto& entry : fs::directory_iterator(cur, ec)) {
            if (ec) break;
            if (entry.is_directory(ec)) {
                subdirs.push_back(entry.path());
            } else if (entry.is_regular_file(ec) &&
                       ascii_lower(entry.path().filename().string()) == "world.wdb") {
                has_wdb = true;
            }
        }
        if (has_wdb) {
            fs::path folder = (ascii_lower(cur.filename().string()) == "data") ? cur.parent_path() : cur;
            found.push_back(folder.string());
        }
        std::sort(subdirs.begin(), subdirs.end());
        for (auto it = subdirs.rbegin(); it != subdirs.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return found;
}

std::optional<std::string> find_world_by_name(const std::string& root, const std::string& world_name) {
    const std::string target = letters::lower(world_name);
    for (const char* sub : {"Worlds", "NewWorlds"}) {
        if (auto dir = find_child_ci(root, sub)) {
            if (auto w = find_child_ci(*dir, world_name)) {
                try {
                    (void)resolve(*w);
                    return *w;
                } catch (const FormatError&) {}
            }
        }
    }
    for (const auto& wpath : find_worlds(root)) {
        if (letters::lower(fs::path(wpath).filename().string()) == target) {
            return wpath;
        }
    }
    return std::nullopt;
}

std::optional<std::string> find_avatar_file(const std::string& vchat_root,
                                            const std::string& world_folder,
                                            const std::string& filename) {
    if (filename.empty()) return std::nullopt;
    // 1. World's Avatars folder
    if (!world_folder.empty()) {
        if (auto av = find_child_ci(world_folder, "Avatars")) {
            if (auto f = find_child_ci(*av, filename)) return *f;
        }
    }
    // 2. Shared\Avatars folder
    if (!vchat_root.empty()) {
        if (auto shared = find_child_ci(vchat_root, "Shared")) {
            if (auto av = find_child_ci(*shared, "Avatars")) {
                if (auto f = find_child_ci(*av, filename)) return *f;
            }
        }
        // 3. Cache folder
        if (auto cache = find_child_ci(vchat_root, "Cache")) {
            if (auto f = find_child_ci(*cache, filename)) return *f;
        }
    }
    return std::nullopt;
}

std::array<double, 16> mat4_mul(const std::array<double, 16>& a, const std::array<double, 16>& b) {
    std::array<double, 16> out{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) {
                sum += a[r * 4 + k] * b[k * 4 + c];
            }
            out[r * 4 + c] = sum;
        }
    }
    return out;
}

std::array<double, 3> mat4_apply(const std::array<double, 16>& m, double x, double y, double z) {
    return {
        x * m[0] + y * m[4] + z * m[8] + m[12],
        x * m[1] + y * m[5] + z * m[9] + m[13],
        x * m[2] + y * m[6] + z * m[10] + m[14]
    };
}

double bearing_from_dir(double dx, double dz) {
    double deg = std::atan2(dx, dz) * (180.0 / kPi);
    deg = std::fmod(deg, 360.0);
    if (deg < 0.0) deg += 360.0;
    return deg;
}

const char* compass_from_bearing(double degrees) {
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) d += 360.0;
    const int idx = static_cast<int>(d / 45.0 + 0.5) % 8;
    return kCompassPoints[idx];
}

std::optional<double> segment_crosses(double ax, double az, double bx, double bz,
                                      double cx, double cz, double dx, double dz) {
    const double rx = bx - ax;
    const double rz = bz - az;
    const double sx = dx - cx;
    const double sz = dz - cz;
    const double denom = rx * sz - rz * sx;
    if (std::abs(denom) < 1e-12) {
        return std::nullopt;
    }
    const double t = ((cx - ax) * sz - (cz - az) * sx) / denom;
    const double u = ((cx - ax) * rz - (cz - az) * rx) / denom;
    if (t >= 0.0 && t <= 1.0 && u >= 0.0 && u <= 1.0) {
        return t;
    }
    return std::nullopt;
}

std::optional<AnimInfo> parse_anim_name(const std::string& frame_name) {
    const std::string low = ascii_lower(frame_name);
    if (low.size() < 8 || low.compare(0, 4, "anim") != 0) {
        return std::nullopt;
    }
    for (size_t i = 4; i < 8; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(low[i]))) {
            return std::nullopt;
        }
    }
    const int frames = (low[4] - '0') * 10 + (low[5] - '0');
    const int period_cs = (low[6] - '0') * 10 + (low[7] - '0');
    if (frames <= 0) return std::nullopt;
    return AnimInfo{frames, period_cs * 0.01};
}

WorldFolder::WorldFolder(const std::string& path) {
    const auto resolved = resolve(path);
    folder_ = resolved.folder;
    data_dir_ = resolved.data_dir;
    wdb_path_ = resolved.wdb_path;
    name_ = fs::path(folder_).filename().string();
    world_ = wdb::load(wdb_path_);

    if (auto img = find_child_ci(folder_, "Images")) {
        images_dirs_.push_back(*img);
    }
    const fs::path parent_root = fs::path(folder_).parent_path().parent_path();
    if (!parent_root.empty()) {
        if (auto shared = find_child_ci(parent_root.string(), "Shared")) {
            if (auto simg = find_child_ci(*shared, "Images")) {
                images_dirs_.push_back(*simg);
            }
            if (auto ssnd = find_child_ci(*shared, "Sounds")) {
                sounds_dirs_.push_back(*ssnd);
            }
        }
    }
    images_dirs_.push_back(data_dir_);
    if (auto snd = find_child_ci(folder_, "Sounds")) {
        sounds_dirs_.insert(sounds_dirs_.begin(), *snd);
    }

    if (auto hpath = find_child_ci(data_dir_, "hotlinks.txt")) {
        try {
            links_ = hotlinks::load(*hpath);
        } catch (const FormatError& err) {
            links_error_ = err.what();
        }
    }

    if (auto ppath = find_child_ci(data_dir_, "world.pal")) {
        try {
            palette_ = palette::load(*ppath);
        } catch (const FormatError&) {
            // Some shipped worlds (e.g. Hanami, Help) have non-RIFF world.pal files; client ignores them.
        }
    }

    if (auto apath = find_child_ci(data_dir_, "about.txt")) {
        try {
            const auto bytes = read_file_bytes(*apath);
            std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
                text.pop_back();
            }
            about_ = letters::read(text);
        } catch (const FormatError&) {}
    }
}

// World files spell file names in the alphabet of the computer they were made on; folders are UTF-8.
std::optional<std::string> WorldFolder::resolve_texture(const std::string& spelled) const {
    const std::string filename = letters::read(spelled);
    if (filename.empty()) return std::nullopt;
    for (const auto& dir : images_dirs_) {
        if (auto f = find_child_ci(dir, filename)) {
            return *f;
        }
    }
    return std::nullopt;
}

std::optional<std::string> WorldFolder::resolve_sound(const std::string& spelled) const {
    const std::string filename = letters::read(spelled);
    if (filename.empty()) return std::nullopt;
    for (const auto& dir : sounds_dirs_) {
        if (auto f = find_child_ci(dir, filename)) {
            return *f;
        }
    }
    return std::nullopt;
}

std::vector<WorldFrame> WorldFolder::frames() const {
    std::vector<WorldFrame> out;
    auto walk = [&](auto&& self, const wdb::Frame& frame,
                    const std::array<double, 16>& parent_m,
                    const std::vector<std::string>& path) -> void {
        const auto m = mat4_mul(f32_mat_to_d(frame.transform), parent_m);
        out.push_back(WorldFrame{&frame, m, path});
        std::vector<std::string> child_path = path;
        if (!frame.name.empty()) {
            child_path.push_back(frame.name);
        }
        for (const auto& child : frame.children) {
            self(self, child, m, child_path);
        }
    };
    const auto root_m = f32_mat_to_d(world_.root.transform);
    for (const auto& child : world_.root.children) {
        walk(walk, child, root_m, {});
    }
    return out;
}

std::optional<Bounds> WorldFolder::frame_bounds(const wdb::Frame& frame,
                                                const std::array<double, 16>& m) const {
    const double inf = std::numeric_limits<double>::infinity();
    Bounds b{{inf, inf, inf}, {-inf, -inf, -inf}};
    bool any = false;
    for (const auto& mesh : frame.meshes) {
        for (const auto& v : mesh.vertices) {
            const auto p = mat4_apply(m, v[0].value(), v[1].value(), v[2].value());
            for (int k = 0; k < 3; ++k) {
                b.lo[k] = std::min(b.lo[k], p[k]);
                b.hi[k] = std::max(b.hi[k], p[k]);
            }
            any = true;
        }
    }
    if (!any) return std::nullopt;
    return b;
}

Bounds WorldFolder::bounds() const {
    const double inf = std::numeric_limits<double>::infinity();
    Bounds b{{inf, inf, inf}, {-inf, -inf, -inf}};
    bool any = false;
    for (const auto& wf : frames()) {
        if (auto fb = frame_bounds(*wf.frame, wf.world_matrix)) {
            for (int k = 0; k < 3; ++k) {
                b.lo[k] = std::min(b.lo[k], fb->lo[k]);
                b.hi[k] = std::max(b.hi[k], fb->hi[k]);
            }
            any = true;
        }
    }
    for (const auto& w : world_.walls) {
        b.lo[0] = std::min({b.lo[0], w.x1.value(), w.x2.value()});
        b.hi[0] = std::max({b.hi[0], w.x1.value(), w.x2.value()});
        b.lo[2] = std::min({b.lo[2], w.z1.value(), w.z2.value()});
        b.hi[2] = std::max({b.hi[2], w.z1.value(), w.z2.value()});
        any = true;
    }
    if (!any) {
        return Bounds{{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
    }
    if (!std::isfinite(b.lo[1])) {
        b.lo[1] = 0.0;
        b.hi[1] = 0.0;
    }
    return b;
}

std::optional<Viewpoint> WorldFolder::viewpoint(const std::string& name) const {
    const std::string target = ascii_lower(name);
    for (const auto& wf : frames()) {
        if (ascii_lower(wf.frame->name) == target) {
            const auto& m = wf.world_matrix;
            Viewpoint vp;
            if (auto fb = frame_bounds(*wf.frame, m)) {
                vp.x = 0.5 * (fb->lo[0] + fb->hi[0]);
                vp.y = 0.5 * (fb->lo[1] + fb->hi[1]);
                vp.z = 0.5 * (fb->lo[2] + fb->hi[2]);
            } else {
                vp.x = m[12];
                vp.y = m[13];
                vp.z = m[14];
            }
            vp.bearing = bearing_from_dir(m[8], m[10]);
            return vp;
        }
    }
    return std::nullopt;
}

Viewpoint WorldFolder::entry_viewpoint() const {
    if (auto vp = viewpoint("avatar")) {
        return *vp;
    }
    if (auto vp = viewpoint("camera1")) {
        return *vp;
    }
    const auto b = bounds();
    return Viewpoint{
        0.5 * (b.lo[0] + b.hi[0]),
        clamp_y(0.5 * (world_.bottom.value() + world_.top.value())),
        0.5 * (b.lo[2] + b.hi[2]),
        0.0
    };
}

WorldFolder::MoveResult WorldFolder::clip_move(double x0, double z0,
                                               double x1, double z1,
                                               double margin) const {
    double best_t = 2.0;
    for (const auto& w : world_.walls) {
        if (auto t = segment_crosses(x0, z0, x1, z1,
                                     w.x1.value(), w.z1.value(),
                                     w.x2.value(), w.z2.value())) {
            if (*t < best_t) {
                best_t = *t;
            }
        }
    }
    if (best_t <= 1.0) {
        const double safe_t = std::max(0.0, best_t - margin);
        return MoveResult{x0 + (x1 - x0) * safe_t, z0 + (z1 - z0) * safe_t, true};
    }
    return MoveResult{x1, z1, false};
}

double WorldFolder::clamp_y(double y) const {
    const double lo = std::min(world_.bottom.value(), world_.top.value());
    const double hi = std::max(world_.bottom.value(), world_.top.value());
    if (lo == 0.0 && hi == 0.0) return y;
    return std::clamp(y, lo, hi);
}

} // namespace vchat::worldfolder
