// OpenVChat SDL3 Client — World scene, textures, HD pack overrides, avatars, and picking.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/vchat.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace openvchat {

struct Vertex {
    float x = 0, y = 0, z = 0;
    float nx = 0, ny = 1, nz = 0;
    float u = 0, v = 0;
    float r = 1, g = 1, b = 1, a = 1;
};

struct TextureData {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;  // RGBA8888, top-down
    bool has_alpha = false;
    bool is_hd = false;
};

struct DrawBatch {
    std::string frame_name;
    int frame_index = 0;
    int texture_id = -1;        // index into WorldScene::textures (-1 = untextured)
    uint8_t quality = vchat::wdb::kQualityGouraud;  // 0=wire, 1=unlit, 2=flat, 3+=gouraud
    bool wrap_u = false;
    bool wrap_v = false;
    int anim_frames = 1;
    double anim_period = 0.0;   // seconds per frame
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

struct SceneLight {
    uint16_t type = vchat::wdb::kLightAmbient;
    float r = 1, g = 1, b = 1;
    float x = 0, y = 0, z = 0;      // world pos (point/spot)
    float dx = 0, dy = -1, dz = 0;  // world dir (directional/spot)
    float constant = 1.0f;
    float linear = 0.0f;
    float quadratic = 0.0f;
};

struct SceneFrameRuntime {
    std::string name;
    int parent_index = -1;
    std::array<float, 16> local_matrix{};
    std::array<float, 16> world_matrix{};
    float spin_axis[3]{0, 0, 0};
    float spin_angle = 0.0f;   // radians per update tick
    float accum_angle = 0.0f;
    bool has_bounds = false;
    float lo[3]{0, 0, 0};
    float hi[3]{0, 0, 0};
    int hotlink_index = -1;    // index into WorldScene::hotlinks, or -1
    bool is_portal_obj = false;
};

struct AvatarSheet {
    std::string key;
    TextureData texture;       // 128 x 2560 (or HD scaled 20-frame vertical strip)
    int frame_count = 20;

    std::array<float, 2> frame_v(int index, bool linear) const {
        const int frame = std::clamp(index, 0, frame_count - 1);
        // A clamped sampler only clamps the whole strip. With linear filtering,
        // stay between the centers of the first and last rows of this pose.
        const float inset = linear ? 0.5f / std::max(texture.height, frame_count) : 0.0f;
        return {static_cast<float>(frame) / frame_count + inset,
                static_cast<float>(frame + 1) / frame_count - inset};
    }
};

struct AvatarBillboard {
    std::string nick;
    std::string avatar_file;
    float x = 0, y = 0, z = 0;
    float height = 1.8f;
    float width = 1.8f;
    int frame_index = 0;       // 0..19
    bool is_back_view = false;
};

struct RenderCamera {
    float x = 0, y = 1.5f, z = 0;
    float yaw = 0;             // radians; 0 = +Z (north), +pi/2 = +X (east)
    float pitch = 0;           // radians
    float fov_deg = 60.0f;
    float near_plane = 0.1f;
    float far_plane = 2000.0f;
};

struct PickHit {
    int hotlink_index = -1;
    std::string frame_name;
    float distance = 0.0f;
};

class WorldScene {
public:
    bool load(const std::string& world_path,
              const std::string& vchat_root,
              const std::string& hd_pack_dir = "",
              std::string* err_out = nullptr);

    void tick(float dt_seconds);

    // Pick closest hotlink/portal object under normalized screen coordinates nx, ny in [-1, 1].
    std::optional<PickHit> pick_hotlink(const RenderCamera& cam, int viewport_w, int viewport_h,
                                        float mouse_x, float mouse_y) const;

    // Check if player entered a walk-in portal (`portal<digit>` with walk_in=true, enabled=true).
    std::optional<int> check_walk_in_portal(float x, float z) const;

    // Load or fetch cached avatar sprite sheet (.png, .vwp, or HD 32-bit PNG override).
    const AvatarSheet* get_or_load_avatar(const std::string& filename,
                                          const std::string& password = "");
    // An uncached lookup never substitutes Default for a broken selection.
    std::optional<AvatarSheet> preview_avatar(const std::string& filename) const;
    void set_avatar_profile(const std::string& config_path);
    bool has_builtin_avatar(const std::string& filename) const;
    void refresh_avatar(const std::string& filename);

    bool loaded() const { return world_folder_ != nullptr; }
    const vchat::worldfolder::WorldFolder* folder() const { return world_folder_.get(); }
    const std::string& name() const { return world_name_; }
    uint32_t background_argb() const { return background_; }
    const std::optional<vchat::palette::Palette>& palette() const { return palette_; }
    const std::vector<TextureData>& textures() const { return textures_; }
    const std::vector<DrawBatch>& batches() const { return batches_; }
    const std::vector<SceneFrameRuntime>& frames() const { return frames_; }
    const std::vector<SceneLight>& lights() const { return lights_; }
    // For people: UTF-8, whatever the file has.
    const std::vector<vchat::hotlinks::Hotlink>& hotlinks() const { return hotlinks_; }
    // A portal's channel as the file has it. Servers know bytes, not letters, so this is what to join.
    const std::string& channel_bytes(size_t hotlink) const { return channel_bytes_[hotlink]; }
    uint64_t upload_generation() const { return upload_gen_; }

    // Helper: quantize RGB to world.pal (or pass through if no valid world.pal).
    vchat::png8::RGB quantize_to_world_palette(uint8_t r, uint8_t g, uint8_t b) const;

    // World math utilities
    static std::array<float, 16> mat4_identity();
    static std::array<float, 16> mat4_mul(const std::array<float, 16>& a, const std::array<float, 16>& b);
    static std::array<float, 16> mat4_axis_angle(float ax, float ay, float az, float rad);
    static std::array<float, 16> mat4_look_at_lh(const RenderCamera& cam);
    static std::array<float, 16> mat4_perspective_lh(float fov_rad, float aspect, float zn, float zf);

private:
    bool read_avatar(AvatarSheet& sheet, const std::string& req, const std::string& password,
                     bool allow_fallback) const;
    void recompute_world_matrices();
    int load_texture(const std::string& filename);
    std::optional<std::string> find_hd_override(const std::string& sub, const std::string& filename) const;

    std::unique_ptr<vchat::worldfolder::WorldFolder> world_folder_;
    std::string vchat_root_;
    std::string hd_pack_dir_;
    std::string world_name_;
    uint32_t background_ = 0xFF101824u;
    std::optional<vchat::palette::Palette> palette_;
    // 5-bit per channel (32x32x32) fast palette quantization LUT built from world.pal
    std::vector<vchat::png8::RGB> palette_lut_;

    std::vector<TextureData> textures_;
    std::unordered_map<std::string, int> texture_index_;
    std::vector<SceneFrameRuntime> frames_;
    std::vector<DrawBatch> batches_;
    std::vector<SceneLight> lights_;
    std::vector<vchat::hotlinks::Hotlink> hotlinks_;
    std::vector<std::string> channel_bytes_;
    std::unordered_map<std::string, AvatarSheet> avatars_;
    std::string avatar_profile_;
    uint64_t avatar_revision_ = 0;
    uint64_t upload_gen_ = 0;
    float elapsed_time_ = 0.0f;
};

} // namespace openvchat
