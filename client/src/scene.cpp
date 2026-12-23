// OpenVChat SDL3 Client — World scene loader, texture/HD-pack loader, avatars, and picking.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "scene.hpp"
#include "custom_avatars.hpp"

#include "vchat/letters.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::array<float, 3> compute_face_normal(const vchat::wdb::Mesh& mesh, const vchat::wdb::Face& face) {
    if (face.vertices.size() < 3) return {0.0f, 1.0f, 0.0f};
    const auto& p0 = mesh.vertices[face.vertices[0]];
    const auto& p1 = mesh.vertices[face.vertices[1]];
    const auto& p2 = mesh.vertices[face.vertices[2]];
    const float ux = p1[0].value() - p0[0].value();
    const float uy = p1[1].value() - p0[1].value();
    const float uz = p1[2].value() - p0[2].value();
    const float vx = p2[0].value() - p0[0].value();
    const float vy = p2[1].value() - p0[1].value();
    const float vz = p2[2].value() - p0[2].value();
    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len > 1e-6f) {
        nx /= len; ny /= len; nz /= len;
    } else {
        nx = 0.0f; ny = 1.0f; nz = 0.0f;
    }
    return {nx, ny, nz};
}

void unpack_argb(uint32_t c, float& r, float& g, float& b, float& a) {
    a = static_cast<float>((c >> 24) & 0xFFu) / 255.0f;
    r = static_cast<float>((c >> 16) & 0xFFu) / 255.0f;
    g = static_cast<float>((c >> 8) & 0xFFu) / 255.0f;
    b = static_cast<float>(c & 0xFFu) / 255.0f;
    if (a == 0.0f) a = 1.0f;
}

bool is_portal_name(const std::string& name) {
    const std::string low = vchat::ascii_lower(name);
    return low.size() >= 7 && low.compare(0, 6, "portal") == 0 &&
           std::isdigit(static_cast<unsigned char>(low[6]));
}

TextureData make_fallback_avatar_texture() {
    TextureData tex;
    tex.width = 128;
    tex.height = 128 * 20;
    tex.has_alpha = true;
    tex.rgba.assign(static_cast<size_t>(tex.width) * tex.height * 4, 0);
    // Clean geometric silhouette fallback when user has no Default.png on disk.
    for (int f = 0; f < 20; ++f) {
        const int y0 = f * 128;
        for (int y = 0; y < 128; ++y) {
            for (int x = 0; x < 128; ++x) {
                const float dx = (x - 64.0f);
                const float dy_head = (y - 36.0f);
                const bool in_head = (dx * dx + dy_head * dy_head) <= 22.0f * 22.0f;
                const bool in_body = (y >= 58 && y <= 118 && std::fabs(dx) <= 26.0f);
                if (in_head || in_body) {
                    const size_t idx = (static_cast<size_t>(y0 + y) * 128 + x) * 4;
                    tex.rgba[idx + 0] = (f == 1) ? 90 : 120;
                    tex.rgba[idx + 1] = 180;
                    tex.rgba[idx + 2] = 230;
                    tex.rgba[idx + 3] = 255;
                }
            }
        }
    }
    return tex;
}

} // namespace

std::array<float, 16> WorldScene::mat4_identity() {
    return {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };
}

std::array<float, 16> WorldScene::mat4_mul(const std::array<float, 16>& a,
                                           const std::array<float, 16>& b) {
    std::array<float, 16> out{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += a[r * 4 + k] * b[k * 4 + c];
            out[r * 4 + c] = s;
        }
    }
    return out;
}

std::array<float, 16> WorldScene::mat4_axis_angle(float ax, float ay, float az, float rad) {
    const float len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-6f || std::fabs(rad) < 1e-7f) return mat4_identity();
    ax /= len; ay /= len; az /= len;
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    const float t = 1.0f - c;
    // Row-vector rotation matrix matching Direct3D RM
    return {
        t * ax * ax + c,      t * ax * ay + s * az, t * ax * az - s * ay, 0,
        t * ax * ay - s * az, t * ay * ay + c,      t * ay * az + s * ax, 0,
        t * ax * az + s * ay, t * ay * az - s * ax, t * az * az + c,      0,
        0,                    0,                    0,                    1
    };
}

std::array<float, 16> WorldScene::mat4_look_at_lh(const RenderCamera& cam) {
    // Left-handed Direct3D coordinate system: +X east, +Y up, +Z north.
    // yaw=0 faces +Z (north), yaw=+pi/2 faces +X (east).
    const float cp = std::cos(cam.pitch);
    const float sp = std::sin(cam.pitch);
    const float sy = std::sin(cam.yaw);
    const float cy = std::cos(cam.yaw);
    const float fx = sy * cp;
    const float fy = sp;
    const float fz = cy * cp;

    // right = normalize(cross(up(0,1,0), forward)) in LH: (fz, 0, -fx)
    float rx = fz;
    float ry = 0.0f;
    float rz = -fx;
    const float rlen = std::sqrt(rx * rx + rz * rz);
    if (rlen > 1e-6f) { rx /= rlen; rz /= rlen; } else { rx = 1.0f; rz = 0.0f; }

    // true up = cross(forward, right)
    const float ux = fy * rz - fz * ry;
    const float uy = fz * rx - fx * rz;
    const float uz = fx * ry - fy * rx;

    const float tx = -(cam.x * rx + cam.y * ry + cam.z * rz);
    const float ty = -(cam.x * ux + cam.y * uy + cam.z * uz);
    const float tz = -(cam.x * fx + cam.y * fy + cam.z * fz);

    // Row-vector view matrix
    return {
        rx, ux, fx, 0,
        ry, uy, fy, 0,
        rz, uz, fz, 0,
        tx, ty, tz, 1
    };
}

std::array<float, 16> WorldScene::mat4_perspective_lh(float fov_rad, float aspect, float zn, float zf) {
    const float ys = 1.0f / std::tan(fov_rad * 0.5f);
    const float xs = ys / std::max(0.01f, aspect);
    const float q = zf / (zf - zn);
    // Row-vector LH perspective mapping z in [zn, zf] -> [0, 1] (Vulkan/SDL_GPU depth convention)
    return {
        xs, 0,  0,       0,
        0,  ys, 0,       0,
        0,  0,  q,       1,
        0,  0, -zn * q,  0
    };
}

std::optional<std::string> WorldScene::find_hd_override(const std::string& sub,
                                                        const std::string& filename) const {
    if (hd_pack_dir_.empty() || filename.empty()) return std::nullopt;
    std::string stem = fs::path(filename).stem().string();
    const std::string png_name = stem + ".png";

    std::vector<std::string> dirs;
    if (!world_name_.empty()) {
        if (auto w = vchat::worldfolder::find_child_ci(hd_pack_dir_, world_name_)) {
            if (auto s = vchat::worldfolder::find_child_ci(*w, sub)) dirs.push_back(*s);
            dirs.push_back(*w);
        }
    }
    if (auto s = vchat::worldfolder::find_child_ci(hd_pack_dir_, sub)) dirs.push_back(*s);
    dirs.push_back(hd_pack_dir_);

    for (const auto& d : dirs) {
        if (auto f = vchat::worldfolder::find_child_ci(d, png_name)) return *f;
        if (auto f = vchat::worldfolder::find_child_ci(d, filename)) return *f;
    }
    return std::nullopt;
}

int WorldScene::load_texture(const std::string& filename) {
    if (filename.empty()) return -1;
    const std::string key = vchat::ascii_lower(filename);
    auto it = texture_index_.find(key);
    if (it != texture_index_.end()) return it->second;

    TextureData tex;
    bool ok = false;

    // 1. Optional HD 32-bit PNG override (falls back to original GIF if absent/invalid).
    if (auto hd_path = find_hd_override("Images", filename)) {
        try {
            auto img = vchat::png8::load_rgba(*hd_path);
            tex.width = static_cast<int>(img.width);
            tex.height = static_cast<int>(img.height);
            tex.rgba = std::move(img.rgba);
            tex.is_hd = true;
            for (size_t i = 3; i < tex.rgba.size(); i += 4) {
                if (tex.rgba[i] < 255) { tex.has_alpha = true; break; }
            }
            ok = (tex.width > 0 && tex.height > 0);
        } catch (const vchat::FormatError&) {}
    }

    // 2. Original V-Chat texture (GIF or PNG) from world/Images or Shared/Images.
    if (!ok && world_folder_) {
        if (auto orig = world_folder_->resolve_texture(filename)) {
            try {
                const auto raw = vchat::read_file_bytes(*orig);
                if (vchat::png8::has_signature(raw.data(), raw.size())) {
                    auto img = vchat::png8::read_rgba(raw);
                    tex.width = static_cast<int>(img.width);
                    tex.height = static_cast<int>(img.height);
                    tex.rgba = std::move(img.rgba);
                    for (size_t i = 3; i < tex.rgba.size(); i += 4) {
                        if (tex.rgba[i] < 255) { tex.has_alpha = true; break; }
                    }
                    ok = (tex.width > 0 && tex.height > 0);
                } else {
                    auto g = vchat::gif::read(raw);
                    tex.width = static_cast<int>(g.image.width);
                    tex.height = static_cast<int>(g.image.height);
                    tex.rgba = g.to_rgba_vchat();
                    for (size_t i = 3; i < tex.rgba.size(); i += 4) {
                        if (tex.rgba[i] < 255) { tex.has_alpha = true; break; }
                    }
                    ok = (tex.width > 0 && tex.height > 0);
                }
            } catch (const vchat::FormatError&) {}
        }
    }

    if (!ok) {
        return -1;
    }
    const int idx = static_cast<int>(textures_.size());
    textures_.push_back(std::move(tex));
    texture_index_[key] = idx;
    return idx;
}

bool WorldScene::load(const std::string& world_path,
                      const std::string& vchat_root,
                      const std::string& hd_pack_dir,
                      std::string* err_out) {
    try {
        vchat_root_ = vchat_root;
        hd_pack_dir_ = hd_pack_dir;
        std::string resolved_path = world_path;
        if (!fs::exists(resolved_path) && !vchat_root.empty()) {
            if (auto found = vchat::worldfolder::find_world_by_name(vchat_root, world_path)) {
                resolved_path = *found;
            }
        }
        world_folder_ = std::make_unique<vchat::worldfolder::WorldFolder>(resolved_path);
    } catch (const std::exception& ex) {
        if (err_out) *err_out = ex.what();
        return false;
    }

    world_name_ = world_folder_->name();
    avatars_.clear(); // Different rooms can ship different images under the same filename.
    background_ = world_folder_->world().background;
    palette_ = world_folder_->world_palette();
    hotlinks_ = world_folder_->links();

    // Build 32x32x32 RGB quantization LUT if world.pal is valid (for Classic backend).
    palette_lut_.clear();
    if (palette_.has_value() && palette_->colours.size() == 256) {
        palette_lut_.resize(32 * 32 * 32);
        for (int r5 = 0; r5 < 32; ++r5) {
            const int r = (r5 << 3) | (r5 >> 2);
            for (int g5 = 0; g5 < 32; ++g5) {
                const int g = (g5 << 3) | (g5 >> 2);
                for (int b5 = 0; b5 < 32; ++b5) {
                    const int b = (b5 << 3) | (b5 >> 2);
                    int best = 0;
                    int best_d = std::numeric_limits<int>::max();
                    for (int i = 0; i < 256; ++i) {
                        const auto& c = palette_->colours[i];
                        const int dr = r - c.r;
                        const int dg = g - c.g;
                        const int db = b - c.b;
                        const int d = dr * dr + dg * dg + db * db;
                        if (d < best_d) {
                            best_d = d;
                            best = i;
                        }
                    }
                    palette_lut_[(r5 << 10) | (g5 << 5) | b5] = palette_->colours[best];
                }
            }
        }
    }

    textures_.clear();
    texture_index_.clear();
    frames_.clear();
    batches_.clear();
    lights_.clear();
    elapsed_time_ = 0.0f;

    // Hotlink lookup by lowercase object name.
    std::unordered_map<std::string, int> hotlink_by_obj;
    for (size_t i = 0; i < hotlinks_.size(); ++i) {
        hotlink_by_obj[vchat::ascii_lower(hotlinks_[i].object)] = static_cast<int>(i);
    }
    channel_bytes_.clear();
    for (auto& link : hotlinks_) {
        channel_bytes_.push_back(link.channel);
        for (std::string* s : {&link.object, &link.address, &link.server, &link.channel, &link.description}) {
            *s = vchat::letters::read(*s);
        }
    }

    // Flatten frame hierarchy preserving parent indices and local transforms.
    auto add_frame = [&](auto&& self, const vchat::wdb::Frame& f, int parent_idx) -> void {
        const int idx = static_cast<int>(frames_.size());
        SceneFrameRuntime rt;
        rt.name = f.name;
        rt.parent_index = parent_idx;
        for (int k = 0; k < 16; ++k) rt.local_matrix[k] = f.transform[k].value();
        rt.world_matrix = rt.local_matrix;
        rt.spin_axis[0] = f.rotation_axis[0].value();
        rt.spin_axis[1] = f.rotation_axis[1].value();
        rt.spin_axis[2] = f.rotation_axis[2].value();
        rt.spin_angle = f.rotation_angle.value();
        rt.is_portal_obj = is_portal_name(f.name);
        auto hit = hotlink_by_obj.find(vchat::ascii_lower(f.name));
        if (hit != hotlink_by_obj.end()) rt.hotlink_index = hit->second;

        const float inf = std::numeric_limits<float>::infinity();
        rt.lo[0] = rt.lo[1] = rt.lo[2] = inf;
        rt.hi[0] = rt.hi[1] = rt.hi[2] = -inf;
        for (const auto& mesh : f.meshes) {
            for (const auto& v : mesh.vertices) {
                rt.has_bounds = true;
                for (int k = 0; k < 3; ++k) {
                    rt.lo[k] = std::min(rt.lo[k], v[k].value());
                    rt.hi[k] = std::max(rt.hi[k], v[k].value());
                }
            }
        }
        frames_.push_back(std::move(rt));

        const auto anim = vchat::worldfolder::parse_anim_name(f.name);

        // Convert each mesh into render batches grouped by (surface, wrap flags).
        for (const auto& mesh : f.meshes) {
            struct BatchKey {
                uint8_t surface;
                uint8_t flags;
                bool operator==(const BatchKey& o) const { return surface == o.surface && flags == o.flags; }
            };
            std::vector<std::pair<BatchKey, DrawBatch>> local_batches;
            auto get_batch = [&](uint8_t surf, uint8_t flags) -> DrawBatch& {
                BatchKey k{surf, flags};
                for (auto& kv : local_batches) {
                    if (kv.first == k) return kv.second;
                }
                DrawBatch b;
                b.frame_name = f.name;
                b.frame_index = idx;
                b.quality = mesh.quality;
                b.wrap_u = (flags & vchat::wdb::kWrapU) != 0;
                b.wrap_v = (flags & vchat::wdb::kWrapV) != 0;
                if (anim.has_value()) {
                    b.anim_frames = anim->frames;
                    b.anim_period = anim->seconds_per_frame;
                }
                if (surf < mesh.surfaces.size() && !mesh.surfaces[surf].texture.empty()) {
                    b.texture_id = load_texture(mesh.surfaces[surf].texture);
                }
                local_batches.push_back({k, std::move(b)});
                return local_batches.back().second;
            };

            for (const auto& face : mesh.faces) {
                if (face.vertices.size() < 3) continue;
                // A damaged or hostile world can name vertices that are not there.
                if (std::any_of(face.vertices.begin(), face.vertices.end(),
                                [&](uint16_t v) { return v >= mesh.vertices.size(); })) {
                    continue;
                }
                DrawBatch& batch = get_batch(face.surface, face.flags);
                const auto fnorm = compute_face_normal(mesh, face);

                float sr = 1.0f, sg = 1.0f, sb = 1.0f, sa = 1.0f;
                if (face.surface < mesh.surfaces.size()) {
                    unpack_argb(mesh.surfaces[face.surface].colour, sr, sg, sb, sa);
                }

                const uint32_t base_v = static_cast<uint32_t>(batch.vertices.size());
                for (size_t c = 0; c < face.vertices.size(); ++c) {
                    const uint16_t vi = face.vertices[c];
                    Vertex v;
                    v.x = mesh.vertices[vi][0].value();
                    v.y = mesh.vertices[vi][1].value();
                    v.z = mesh.vertices[vi][2].value();
                    if (mesh.quality == vchat::wdb::kQualityFlat || mesh.normals.empty() ||
                        c >= face.normals.size() || face.normals[c] >= mesh.normals.size()) {
                        v.nx = fnorm[0]; v.ny = fnorm[1]; v.nz = fnorm[2];
                    } else {
                        const auto& n = mesh.normals[face.normals[c]];
                        v.nx = n[0].value(); v.ny = n[1].value(); v.nz = n[2].value();
                    }
                    if (vi < mesh.uvs.size()) {
                        v.u = mesh.uvs[vi][0].value();
                        // V-Chat .wdb v runs up from the bottom of the texture image!
                        v.v = 1.0f - mesh.uvs[vi][1].value();
                    }
                    if (mesh.colour_source == vchat::wdb::kColourFromVertex && vi < mesh.vertex_colours.size()) {
                        unpack_argb(mesh.vertex_colours[vi], v.r, v.g, v.b, v.a);
                    } else {
                        v.r = sr; v.g = sg; v.b = sb; v.a = sa;
                    }
                    batch.vertices.push_back(v);
                }

                // Fan-triangulate convex polygon faces.
                const size_t added = batch.vertices.size() - base_v;
                for (size_t t = 1; t + 1 < added; ++t) {
                    batch.indices.push_back(base_v);
                    batch.indices.push_back(base_v + static_cast<uint32_t>(t));
                    batch.indices.push_back(base_v + static_cast<uint32_t>(t + 1));
                }
            }

            for (auto& kv : local_batches) {
                if (!kv.second.indices.empty()) {
                    // Direct3D Retained Mode defaults to texture wrap addressing for tiled UVs
                    // outside [0, 1] even when WDB face wrap flags (seam interpolation) are 0.
                    if (!kv.second.wrap_u || !kv.second.wrap_v) {
                        for (const auto& v : kv.second.vertices) {
                            if (v.u < -1e-4f || v.u > 1.0f + 1e-4f) kv.second.wrap_u = true;
                            if (v.v < -1e-4f || v.v > 1.0f + 1e-4f) kv.second.wrap_v = true;
                            if (kv.second.wrap_u && kv.second.wrap_v) break;
                        }
                    }
                    batches_.push_back(std::move(kv.second));
                }
            }
        }

        // Collect frame lights (world coordinates updated right after matrix pass).
        for (const auto& l : f.lights) {
            SceneLight sl;
            sl.type = l.type;
            float la = 1.0f;
            unpack_argb(l.colour, sl.r, sl.g, sl.b, la);
            sl.constant = l.constant.value();
            sl.linear = l.linear.value();
            sl.quadratic = l.quadratic.value();
            // Store frame index temporarily in dx? Better: evaluate after world matrices below!
            // Keep light linked via index by attaching in second pass below.
            (void)sl;
        }

        for (const auto& child : f.children) {
            self(self, child, idx);
        }
    };

    add_frame(add_frame, world_folder_->world().root, -1);
    recompute_world_matrices();

    // Extract world-space lights from frames.
    size_t f_cursor = 0;
    auto collect_lights = [&](auto&& self, const vchat::wdb::Frame& f) -> void {
        const auto& wm = frames_[f_cursor++].world_matrix;
        for (const auto& l : f.lights) {
            SceneLight sl;
            sl.type = l.type;
            float la = 1.0f;
            unpack_argb(l.colour, sl.r, sl.g, sl.b, la);
            sl.x = wm[12]; sl.y = wm[13]; sl.z = wm[14];
            // Forward +Z axis of light frame
            float dx = wm[8], dy = wm[9], dz = wm[10];
            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (len > 1e-5f) { dx /= len; dy /= len; dz /= len; }
            else { dx = 0.3f; dy = -0.8f; dz = 0.5f; }
            sl.dx = dx; sl.dy = dy; sl.dz = dz;
            sl.constant = l.constant.value();
            sl.linear = l.linear.value();
            sl.quadratic = l.quadratic.value();
            lights_.push_back(sl);
        }
        for (const auto& c : f.children) {
            self(self, c);
        }
    };
    collect_lights(collect_lights, world_folder_->world().root);

    upload_gen_++;
    return true;
}

void WorldScene::recompute_world_matrices() {
    for (size_t i = 0; i < frames_.size(); ++i) {
        auto& f = frames_[i];
        std::array<float, 16> local = f.local_matrix;
        if (std::fabs(f.accum_angle) > 1e-6f) {
            local = mat4_mul(mat4_axis_angle(f.spin_axis[0], f.spin_axis[1], f.spin_axis[2], f.accum_angle), local);
        }
        if (f.parent_index >= 0) {
            f.world_matrix = mat4_mul(local, frames_[static_cast<size_t>(f.parent_index)].world_matrix);
        } else {
            f.world_matrix = local;
        }
    }
}

void WorldScene::tick(float dt_seconds) {
    elapsed_time_ += dt_seconds;
    bool any_spin = false;
    // V-Chat Author stores SPIN angle per update (~20 Hz original rate).
    const float ticks = dt_seconds * 20.0f;
    for (auto& f : frames_) {
        if (std::fabs(f.spin_angle) > 1e-6f) {
            f.accum_angle = std::fmod(f.accum_angle + f.spin_angle * ticks, 2.0f * kPi);
            any_spin = true;
        }
    }
    if (any_spin) {
        recompute_world_matrices();
    }
}

vchat::png8::RGB WorldScene::quantize_to_world_palette(uint8_t r, uint8_t g, uint8_t b) const {
    if (palette_lut_.empty()) return vchat::png8::RGB{r, g, b};
    return palette_lut_[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)];
}

std::optional<PickHit> WorldScene::pick_hotlink(const RenderCamera& cam,
                                                int viewport_w, int viewport_h,
                                                float mouse_x, float mouse_y) const {
    if (viewport_w <= 0 || viewport_h <= 0) return std::nullopt;
    const float aspect = static_cast<float>(viewport_w) / static_cast<float>(viewport_h);
    const float tan_half = std::tan(cam.fov_deg * kPi / 360.0f);
    const float ndc_x = (2.0f * mouse_x / static_cast<float>(viewport_w)) - 1.0f;
    const float ndc_y = 1.0f - (2.0f * mouse_y / static_cast<float>(viewport_h));

    // Ray in camera space (LH: +Z forward, +X right, +Y up)
    const float cx = ndc_x * aspect * tan_half;
    const float cy = ndc_y * tan_half;
    const float cz = 1.0f;

    const auto view = mat4_look_at_lh(cam);
    // Transpose upper 3x3 of view matrix gives camera-to-world rotation
    float rdx = cx * view[0] + cy * view[1] + cz * view[2];
    float rdy = cx * view[4] + cy * view[5] + cz * view[6];
    float rdz = cx * view[8] + cy * view[9] + cz * view[10];
    const float rlen = std::sqrt(rdx * rdx + rdy * rdy + rdz * rdz);
    if (rlen < 1e-6f) return std::nullopt;
    rdx /= rlen; rdy /= rlen; rdz /= rlen;

    std::optional<PickHit> best;
    for (const auto& f : frames_) {
        if (f.hotlink_index < 0 || !f.has_bounds) continue;
        // Transform local AABB corners into world-space AABB
        float wlo[3] = {1e30f, 1e30f, 1e30f};
        float whi[3] = {-1e30f, -1e30f, -1e30f};
        for (int mask = 0; mask < 8; ++mask) {
            const float lx = (mask & 1) ? f.hi[0] : f.lo[0];
            const float ly = (mask & 2) ? f.hi[1] : f.lo[1];
            const float lz = (mask & 4) ? f.hi[2] : f.lo[2];
            const auto& m = f.world_matrix;
            const float wx = lx * m[0] + ly * m[4] + lz * m[8] + m[12];
            const float wy = lx * m[1] + ly * m[5] + lz * m[9] + m[13];
            const float wz = lx * m[2] + ly * m[6] + lz * m[10] + m[14];
            wlo[0] = std::min(wlo[0], wx); whi[0] = std::max(whi[0], wx);
            wlo[1] = std::min(wlo[1], wy); whi[1] = std::max(whi[1], wy);
            wlo[2] = std::min(wlo[2], wz); whi[2] = std::max(whi[2], wz);
        }
        // Slab ray-AABB intersection
        const float orig[3] = {cam.x, cam.y, cam.z};
        const float dir[3] = {rdx, rdy, rdz};
        float tmin = 0.0f, tmax = 1e30f;
        bool hit = true;
        for (int k = 0; k < 3; ++k) {
            if (std::fabs(dir[k]) < 1e-6f) {
                if (orig[k] < wlo[k] || orig[k] > whi[k]) { hit = false; break; }
            } else {
                float t1 = (wlo[k] - orig[k]) / dir[k];
                float t2 = (whi[k] - orig[k]) / dir[k];
                if (t1 > t2) std::swap(t1, t2);
                tmin = std::max(tmin, t1);
                tmax = std::min(tmax, t2);
                if (tmin > tmax) { hit = false; break; }
            }
        }
        if (hit && tmax > 0.0f) {
            const float dist = std::max(0.0f, tmin);
            const auto& link = hotlinks_[static_cast<size_t>(f.hotlink_index)];
            if (link.kind == vchat::hotlinks::kPortal && dist > static_cast<float>(link.reach)) {
                continue;
            }
            if (!best.has_value() || dist < best->distance) {
                best = PickHit{f.hotlink_index, f.name, dist};
            }
        }
    }
    return best;
}

std::optional<int> WorldScene::check_walk_in_portal(float x, float z) const {
    for (const auto& f : frames_) {
        if (!f.is_portal_obj || f.hotlink_index < 0 || !f.has_bounds) continue;
        const auto& link = hotlinks_[static_cast<size_t>(f.hotlink_index)];
        if (link.kind != vchat::hotlinks::kPortal || !link.walk_in || !link.enabled) continue;

        float wlo_x = 1e30f, whi_x = -1e30f, wlo_z = 1e30f, whi_z = -1e30f;
        for (int mask = 0; mask < 8; ++mask) {
            const float lx = (mask & 1) ? f.hi[0] : f.lo[0];
            const float ly = (mask & 2) ? f.hi[1] : f.lo[1];
            const float lz = (mask & 4) ? f.hi[2] : f.lo[2];
            const auto& m = f.world_matrix;
            const float wx = lx * m[0] + ly * m[4] + lz * m[8] + m[12];
            const float wz = lx * m[2] + ly * m[6] + lz * m[10] + m[14];
            wlo_x = std::min(wlo_x, wx); whi_x = std::max(whi_x, wx);
            wlo_z = std::min(wlo_z, wz); whi_z = std::max(whi_z, wz);
        }
        if (x >= wlo_x - 0.5f && x <= whi_x + 0.5f && z >= wlo_z - 0.5f && z <= whi_z + 0.5f) {
            return f.hotlink_index;
        }
    }
    return std::nullopt;
}

void WorldScene::set_avatar_profile(const std::string& config_path) {
    if (avatar_profile_ != config_path) {
        avatar_profile_ = config_path;
        avatars_.clear();
        ++avatar_revision_;
    }
}

bool WorldScene::has_builtin_avatar(const std::string& filename) const {
    return find_hd_override("Avatars", filename).has_value() ||
           vchat::worldfolder::find_avatar_file(vchat_root_, world_folder_ ? world_folder_->folder() : "", filename).has_value();
}

void WorldScene::refresh_avatar(const std::string& filename) {
    avatars_.erase(vchat::ascii_lower(filename));
    ++avatar_revision_;
}

const AvatarSheet* WorldScene::get_or_load_avatar(const std::string& filename,
                                                  const std::string& password) {
    const std::string req = filename.empty() ? "Default.png" : filename;
    const std::string key = vchat::ascii_lower(req);
    auto it = avatars_.find(key);
    if (it != avatars_.end()) return &it->second;

    AvatarSheet sheet;
    // A fallback portrait or a removed copy can share the new sheet's name.
    sheet.key = key + ":" + std::to_string(avatar_revision_);
    if (!read_avatar(sheet, req, password, true)) sheet.texture = make_fallback_avatar_texture();
    auto [inserted, _] = avatars_.emplace(key, std::move(sheet));
    return &inserted->second;
}

std::optional<AvatarSheet> WorldScene::preview_avatar(const std::string& filename) const {
    AvatarSheet sheet;
    try {
        if (!read_avatar(sheet, filename, "", false)) return std::nullopt;
    } catch (const std::filesystem::filesystem_error&) {
        return std::nullopt;
    }
    const auto& t=sheet.texture;
    if (t.width<=0 || t.height/20!=t.width || t.height%20 || t.rgba.size()!=size_t(t.width)*t.height*4)
        return std::nullopt;
    return std::optional<AvatarSheet>(std::move(sheet));
}

bool WorldScene::read_avatar(AvatarSheet& sheet, const std::string& req, const std::string& password,
                             bool allow_fallback) const {
    bool ok = false;

    // 1. Optional HD 32-bit PNG avatar pack override.
    if (auto hd = find_hd_override("Avatars", req)) {
        try {
            auto img = vchat::png8::load_rgba(*hd);
            if (img.width > 0 && img.height > 0) {
                sheet.texture.width = static_cast<int>(img.width);
                sheet.texture.height = static_cast<int>(img.height);
                sheet.texture.rgba = std::move(img.rgba);
                sheet.texture.has_alpha = true;
                sheet.texture.is_hd = true;
                ok = true;
            }
        } catch (const vchat::FormatError&) {}
    }

    // 2. Original V-Chat avatar (.png or .vwp) from World/Avatars, Shared/Avatars, or Cache.
    auto try_load_file = [&](const std::string& path) -> bool {
        try {
            auto av = vchat::avatar::load(path, password.empty() ? std::nullopt : std::optional<std::string>(password));
            sheet.texture.width = static_cast<int>(av.image.width);
            sheet.texture.height = static_cast<int>(av.image.height);
            sheet.texture.rgba = av.image.to_rgba(std::nullopt, vchat::avatar::kTransparent);
            sheet.texture.has_alpha = true;
            return true;
        } catch (const vchat::FormatError&) {
            return false;
        }
    };

    const std::string wf_dir = world_folder_ ? world_folder_->folder() : "";
    if (!ok) {
        if (auto p = vchat::worldfolder::find_avatar_file(vchat_root_, wf_dir, req)) {
            ok = try_load_file(*p);
        }
    }
    // Profile copies never replace world, shared, cache or HD assets.
    if (!ok && !avatar_profile_.empty() && custom::public_name(req)) {
        try {
            auto path = custom::find(custom::library(avatar_profile_), req);
            if (!path.empty()) {
                auto sheet_data = custom::read(path);
                sheet.texture.width = int(sheet_data.image.width);
                sheet.texture.height = int(sheet_data.image.height);
                sheet.texture.rgba = sheet_data.image.to_rgba(std::nullopt, vchat::avatar::kTransparent);
                sheet.texture.has_alpha = true;
                ok = true;
            }
        } catch (const std::exception&) {
            // A missing or damaged custom copy can still fall back to Default.
        }
    }
    if (!ok && allow_fallback && vchat::ascii_lower(req) != "default.png") {
        if (auto p = vchat::worldfolder::find_avatar_file(vchat_root_, wf_dir, "Default.png"))
            ok = try_load_file(*p);
    }
    return ok;
}

} // namespace openvchat
