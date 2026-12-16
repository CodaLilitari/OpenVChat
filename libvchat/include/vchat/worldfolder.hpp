// OpenVChat libvchat — World folder discovery, transforms, bounds, viewpoints, and wall collisions.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/hotlinks.hpp"
#include "vchat/palette.hpp"
#include "vchat/wdb.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace vchat::worldfolder {

struct WorldPaths {
    std::string folder;
    std::string data_dir;
    std::string wdb_path;
};

struct Viewpoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double bearing = 0.0;  // 0 north (+z), 90 east (+x)
};

struct WorldFrame {
    const wdb::Frame* frame = nullptr;
    std::array<double, 16> world_matrix{};
    std::vector<std::string> path;
};

struct Bounds {
    std::array<double, 3> lo{0.0, 0.0, 0.0};
    std::array<double, 3> hi{0.0, 0.0, 0.0};
};

// Case-insensitive child lookup inside a directory (handles Windows filenames on Linux/macOS).
std::optional<std::string> find_child_ci(const std::string& dir, const std::string& name);

// Resolve world folder, Data folder, and world.wdb path from any of them.
WorldPaths resolve(const std::string& path);

// Find all world folders under root (V-Chat install, Worlds/, NewWorlds/, or arbitrary folder).
std::vector<std::string> find_worlds(const std::string& root, size_t limit = 500);

// Find a world folder by name under a V-Chat install root (checks Worlds/, NewWorlds/, direct).
std::optional<std::string> find_world_by_name(const std::string& root, const std::string& world_name);

// Find an avatar file (.png or .vwp) in world/Avatars, Shared/Avatars, or Cache.
std::optional<std::string> find_avatar_file(const std::string& vchat_root,
                                            const std::string& world_folder,
                                            const std::string& filename);

// Row-vector 4x4 matrix multiply and point transform (Direct3D convention).
std::array<double, 16> mat4_mul(const std::array<double, 16>& a, const std::array<double, 16>& b);
std::array<double, 3> mat4_apply(const std::array<double, 16>& m, double x, double y, double z);
double bearing_from_dir(double dx, double dz);
const char* compass_from_bearing(double degrees);

// Segment intersection along x-z ground plane. Returns fraction t in [0, 1] along (ax,az)->(bx,bz).
std::optional<double> segment_crosses(double ax, double az, double bx, double bz,
                                      double cx, double cz, double dx, double dz);

struct AnimInfo {
    int frames = 1;
    double seconds_per_frame = 0.0;
};

// Parse V-Chat animated texture frame names (`ANIMffpp`, e.g. ANIM0410 -> 4 frames, 0.10 s).
std::optional<AnimInfo> parse_anim_name(const std::string& frame_name);

class WorldFolder {
public:
    explicit WorldFolder(const std::string& path);

    const std::string& folder() const { return folder_; }
    const std::string& data_dir() const { return data_dir_; }
    const std::string& wdb_path() const { return wdb_path_; }
    const std::string& name() const { return name_; }
    const wdb::World& world() const { return world_; }
    const std::vector<hotlinks::Hotlink>& links() const { return links_; }
    const std::optional<std::string>& links_error() const { return links_error_; }
    const std::optional<palette::Palette>& world_palette() const { return palette_; }
    const std::optional<std::string>& about() const { return about_; }

    std::optional<std::string> resolve_texture(const std::string& filename) const;
    std::optional<std::string> resolve_sound(const std::string& filename) const;
    std::vector<WorldFrame> frames() const;
    std::optional<Bounds> frame_bounds(const wdb::Frame& frame, const std::array<double, 16>& m) const;
    Bounds bounds() const;
    std::optional<Viewpoint> viewpoint(const std::string& name) const;
    Viewpoint entry_viewpoint() const;

    // Test whether walking from (x0, z0) to (x1, z1) crosses any collision wall.
    // Returns clamped destination (just before wall) and whether blocked.
    struct MoveResult {
        double x = 0.0;
        double z = 0.0;
        bool blocked = false;
    };
    MoveResult clip_move(double x0, double z0, double x1, double z1, double margin = 0.05) const;
    double clamp_y(double y) const;

private:
    std::string folder_;
    std::string data_dir_;
    std::string wdb_path_;
    std::string name_;
    wdb::World world_;
    std::vector<std::string> images_dirs_;
    std::vector<std::string> sounds_dirs_;
    std::vector<hotlinks::Hotlink> links_;
    std::optional<std::string> links_error_;
    std::optional<palette::Palette> palette_;
    std::optional<std::string> about_;
};

} // namespace vchat::worldfolder
