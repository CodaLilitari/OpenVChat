// OpenVChat SDL3 Client — Classic V-Chat Renderer & RGBA PNG encoder.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "renderer_classic.hpp"
#include "classic_layout.hpp"

#include <zlib.h>

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#  include <imgui_impl_sdl3.h>
#  include <imgui_impl_sdlrenderer3.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openvchat {

namespace {

constexpr float kPi = 3.14159265358979323846f;

void write_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void png_chunk(std::vector<uint8_t>& out, const char kind[4], const uint8_t* data, size_t len) {
    write_be32(out, static_cast<uint32_t>(len));
    const size_t pos = out.size();
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(kind), reinterpret_cast<const uint8_t*>(kind) + 4);
    if (len > 0) out.insert(out.end(), data, data + len);
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data() + pos, static_cast<uInt>(4 + len));
    write_be32(out, static_cast<uint32_t>(crc));
}

struct ClipVert {
    float x, y, z, w;
    float u, v;
    float r, g, b, a;
};

ClipVert lerp_clip(const ClipVert& a, const ClipVert& b, float t) {
    return ClipVert{
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
        a.w + (b.w - a.w) * t,
        a.u + (b.u - a.u) * t,
        a.v + (b.v - a.v) * t,
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    };
}

// Clip polygon against near plane z >= 0 (Direct3D / Vulkan clip volume 0 <= z <= w).
int clip_near_plane(const ClipVert* in, int count, ClipVert* out) {
    int out_n = 0;
    for (int i = 0; i < count; ++i) {
        const ClipVert& a = in[i];
        const ClipVert& b = in[(i + 1) % count];
        const float da = a.z;
        const float db = b.z;
        const bool in_a = (da >= 0.0f && a.w > 1e-4f);
        const bool in_b = (db >= 0.0f && b.w > 1e-4f);
        if (in_a && in_b) {
            out[out_n++] = b;
        } else if (in_a && !in_b) {
            const float denom = da - db;
            const float t = (std::fabs(denom) > 1e-6f) ? (da / denom) : 0.0f;
            out[out_n++] = lerp_clip(a, b, std::clamp(t, 0.0f, 1.0f));
        } else if (!in_a && in_b) {
            const float denom = da - db;
            const float t = (std::fabs(denom) > 1e-6f) ? (da / denom) : 0.0f;
            out[out_n++] = lerp_clip(a, b, std::clamp(t, 0.0f, 1.0f));
            out[out_n++] = b;
        }
    }
    return out_n;
}

inline uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

void eval_lighting(const std::vector<SceneLight>& lights,
                   float wx, float wy, float wz,
                   float nx, float ny, float nz,
                   float& out_r, float& out_g, float& out_b) {
    float ar = 0.0f, ag = 0.0f, ab = 0.0f;
    bool has_ambient = false;
    bool has_non_ambient = false;
    float lr = 0.0f, lg = 0.0f, lb = 0.0f;

    for (const auto& l : lights) {
        if (l.type == vchat::wdb::kLightAmbient) {
            ar += l.r; ag += l.g; ab += l.b;
            has_ambient = true;
        } else if (l.type == vchat::wdb::kLightDirectional) {
            has_non_ambient = true;
            const float ndotl = std::max(0.0f, -(nx * l.dx + ny * l.dy + nz * l.dz));
            const float back = std::max(0.0f, (nx * l.dx + ny * l.dy + nz * l.dz)) * 0.15f;
            lr += l.r * (ndotl + back);
            lg += l.g * (ndotl + back);
            lb += l.b * (ndotl + back);
        } else {
            has_non_ambient = true;
            const float tx = l.x - wx, ty = l.y - wy, tz = l.z - wz;
            const float d = std::sqrt(tx * tx + ty * ty + tz * tz);
            if (d > 1e-4f) {
                const float inv_d = 1.0f / d;
                const float ndotl = std::max(0.0f, (nx * tx + ny * ty + nz * tz) * inv_d);
                const float att = 1.0f / std::max(0.25f, l.constant + l.linear * d + l.quadratic * d * d);
                lr += l.r * ndotl * att;
                lg += l.g * ndotl * att;
                lb += l.b * ndotl * att;
            }
        }
    }
    if (!has_ambient) {
        ar = ag = ab = 0.38f;
    }
    if (!has_non_ambient) {
        // Default mild directional key light if a world defines no directional/point lights.
        const float ndotl = std::max(0.0f, nx * 0.35f + ny * 0.85f + nz * 0.40f);
        lr = lg = lb = 0.65f * ndotl;
    }
    out_r = std::clamp(ar + lr, 0.0f, 1.4f);
    out_g = std::clamp(ag + lg, 0.0f, 1.4f);
    out_b = std::clamp(ab + lb, 0.0f, 1.4f);
}

inline void sample_texture(const TextureData& tex, float u, float v,
                           bool wrap_u, bool wrap_v, bool bilinear, bool weight_alpha,
                           int anim_frames, int anim_frame_idx,
                           float& r, float& g, float& b, float& a) {
    if (wrap_u) {
        u = u - std::floor(u);
    } else {
        u = std::clamp(u, 0.0f, 0.9999f);
    }
    if (wrap_v) {
        v = v - std::floor(v);
    } else {
        v = std::clamp(v, 0.0f, 0.9999f);
    }
    if (anim_frames > 1) {
        const float step = 1.0f / static_cast<float>(anim_frames);
        v = (static_cast<float>(anim_frame_idx % anim_frames) + v) * step;
    }

    if (!bilinear) {
        const int tx = std::clamp(static_cast<int>(u * tex.width), 0, tex.width - 1);
        const int ty = std::clamp(static_cast<int>(v * tex.height), 0, tex.height - 1);
        const size_t idx = (static_cast<size_t>(ty) * tex.width + tx) * 4;
        r = tex.rgba[idx + 0] * (1.0f / 255.0f);
        g = tex.rgba[idx + 1] * (1.0f / 255.0f);
        b = tex.rgba[idx + 2] * (1.0f / 255.0f);
        a = tex.rgba[idx + 3] * (1.0f / 255.0f);
        return;
    }

    const float fx = u * tex.width - 0.5f;
    const float fy = v * tex.height - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - x0;
    const float ty = fy - y0;
    auto fetch = [&](int x, int y, float w_factor, float& cr, float& cg, float& cb, float& ca) {
        x = wrap_u ? ((x % tex.width) + tex.width) % tex.width : std::clamp(x, 0, tex.width - 1);
        y = wrap_v ? ((y % tex.height) + tex.height) % tex.height : std::clamp(y, 0, tex.height - 1);
        const size_t idx = (static_cast<size_t>(y) * tex.width + x) * 4;
        // Modern's software fallback must ignore the RGB of transparent
        // avatar pixels during filtering, just like the GPU upload.
        const float color_weight = weight_alpha ? w_factor * tex.rgba[idx + 3] : w_factor;
        cr += tex.rgba[idx + 0] * color_weight;
        cg += tex.rgba[idx + 1] * color_weight;
        cb += tex.rgba[idx + 2] * color_weight;
        ca += tex.rgba[idx + 3] * w_factor;
    };
    r = g = b = a = 0.0f;
    fetch(x0, y0, (1 - tx) * (1 - ty), r, g, b, a);
    fetch(x0 + 1, y0, tx * (1 - ty), r, g, b, a);
    fetch(x0, y0 + 1, (1 - tx) * ty, r, g, b, a);
    fetch(x0 + 1, y0 + 1, tx * ty, r, g, b, a);
    const float scale = weight_alpha && a > 0.0f ? 1.0f / (a * 255.0f) : 1.0f / 255.0f;
    r *= scale;
    g *= scale;
    b *= scale;
    a *= (1.0f / 255.0f);
}

void draw_line_2d(std::vector<uint8_t>& color_buf, std::vector<float>& depth_buf,
                  int w, int h,
                  float x0, float y0, float z0,
                  float x1, float y1, float z1,
                  uint8_t r, uint8_t g, uint8_t b) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const int steps = std::max(1, static_cast<int>(std::max(std::fabs(dx), std::fabs(dy))));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const int x = static_cast<int>(x0 + dx * t);
        const int y = static_cast<int>(y0 + dy * t);
        const float z = z0 + (z1 - z0) * t;
        if (x >= 0 && x < w && y >= 0 && y < h && z >= 0.0f && z <= 1.0f) {
            const size_t p = static_cast<size_t>(y) * w + x;
            if (z <= depth_buf[p] + 1e-4f) {
                depth_buf[p] = z;
                color_buf[4 * p + 0] = r;
                color_buf[4 * p + 1] = g;
                color_buf[4 * p + 2] = b;
                color_buf[4 * p + 3] = 255;
            }
        }
    }
}

} // namespace

std::vector<uint8_t> encode_rgba_png(const uint8_t* rgba, int width, int height) {
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    write_be32(ihdr, static_cast<uint32_t>(width));
    write_be32(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(6);  // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    png_chunk(out, "IHDR", ihdr.data(), ihdr.size());

    const size_t row_bytes = static_cast<size_t>(width) * 4;
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (row_bytes + 1));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba + static_cast<size_t>(y) * row_bytes;
        raw.insert(raw.end(), row, row + row_bytes);
    }
    uLongf bound = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> zbuf(bound);
    compress2(zbuf.data(), &bound, raw.data(), static_cast<uLong>(raw.size()), 6);
    zbuf.resize(bound);
    png_chunk(out, "IDAT", zbuf.data(), zbuf.size());
    png_chunk(out, "IEND", nullptr, 0);
    return out;
}

ClassicRenderer::~ClassicRenderer() {
    shutdown();
}

bool ClassicRenderer::init(SDL_Window* window, int width, int height, bool headless,
                           const RenderOptions& opts, std::string* err_out) {
    window_ = window;
    headless_ = headless;
    opts_ = opts;
    width_ = std::max(1, width);
    height_ = std::max(1, height);
    color_buf_.assign(static_cast<size_t>(width_) * height_ * 4, 0);
    depth_buf_.assign(static_cast<size_t>(width_) * height_, 1.0f);

    if (!headless_ && window_) {
        sdl_renderer_ = SDL_CreateRenderer(window_, nullptr);
        if (!sdl_renderer_) {
            if (err_out) *err_out = std::string("SDL_CreateRenderer failed: ") + SDL_GetError();
            return false;
        }
        fb_texture_ = SDL_CreateTexture(sdl_renderer_, SDL_PIXELFORMAT_RGBA32,
                                        SDL_TEXTUREACCESS_STREAMING, width_, height_);
        if (fb_texture_) {
            SDL_SetTextureScaleMode(fb_texture_, SDL_SCALEMODE_NEAREST);
        }
#ifdef OPENVCHAT_HAS_IMGUI
        if (ImGui::GetCurrentContext()) {
            ImGui_ImplSDL3_InitForSDLRenderer(window_, sdl_renderer_);
            ImGui_ImplSDLRenderer3_Init(sdl_renderer_);
            imgui_inited_ = true;
        }
#endif
    }
    return true;
}

void ClassicRenderer::reset_portrait() {
    if (portrait_) SDL_DestroyTexture(portrait_);
    portrait_ = nullptr;
    portrait_key_.clear();
}

SDL_Texture* ClassicRenderer::portrait(const AvatarSheet& sheet) {
    if (!sdl_renderer_) return nullptr;
    if (portrait_ && portrait_key_ == sheet.key) return portrait_;
    reset_portrait();
    const auto& tex = sheet.texture;
    portrait_ = SDL_CreateTexture(sdl_renderer_, SDL_PIXELFORMAT_RGBA32,
                                  SDL_TEXTUREACCESS_STATIC, tex.width, tex.height);
    if (portrait_) {
        SDL_SetTextureBlendMode(portrait_, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(portrait_, SDL_SCALEMODE_NEAREST);
        if (SDL_UpdateTexture(portrait_, nullptr, tex.rgba.data(), tex.width * 4))
            portrait_key_ = sheet.key;
        else reset_portrait();
    }
    return portrait_;
}

void ClassicRenderer::shutdown() {
    reset_portrait();
#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_) {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        imgui_inited_ = false;
    }
#endif
    if (fb_texture_) {
        SDL_DestroyTexture(fb_texture_);
        fb_texture_ = nullptr;
    }
    if (sdl_renderer_) {
        SDL_DestroyRenderer(sdl_renderer_);
        sdl_renderer_ = nullptr;
    }
    window_ = nullptr;
}

void ClassicRenderer::resize(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    color_buf_.assign(static_cast<size_t>(width_) * height_ * 4, 0);
    depth_buf_.assign(static_cast<size_t>(width_) * height_, 1.0f);
    if (sdl_renderer_) {
        if (fb_texture_) SDL_DestroyTexture(fb_texture_);
        fb_texture_ = SDL_CreateTexture(sdl_renderer_, SDL_PIXELFORMAT_RGBA32,
                                        SDL_TEXTUREACCESS_STREAMING, width_, height_);
        if (fb_texture_) {
            SDL_SetTextureScaleMode(fb_texture_, SDL_SCALEMODE_NEAREST);
        }
    }
}

void ClassicRenderer::begin_imgui_frame() {
#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_) {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
    }
#endif
}

void ClassicRenderer::render_software(WorldScene& scene,
                                      const RenderCamera& cam,
                                      const std::vector<AvatarBillboard>& billboards,
                                      float elapsed_seconds,
                                      bool bilinear_filter,
                                      bool use_palette) {
    const int w = width_;
    const int h = height_;
    const uint32_t bg = scene.background_argb();
    uint8_t bg_r = static_cast<uint8_t>((bg >> 16) & 0xFFu);
    uint8_t bg_g = static_cast<uint8_t>((bg >> 8) & 0xFFu);
    uint8_t bg_b = static_cast<uint8_t>(bg & 0xFFu);
    if (use_palette) {
        const auto q = scene.quantize_to_world_palette(bg_r, bg_g, bg_b);
        bg_r = q.r; bg_g = q.g; bg_b = q.b;
    }

    const size_t total = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < total; ++i) {
        color_buf_[4 * i + 0] = bg_r;
        color_buf_[4 * i + 1] = bg_g;
        color_buf_[4 * i + 2] = bg_b;
        color_buf_[4 * i + 3] = 255;
        depth_buf_[i] = 1.0f;
    }

    const float aspect = static_cast<float>(w) / static_cast<float>(h);
    const auto view = WorldScene::mat4_look_at_lh(cam);
    const auto proj = WorldScene::mat4_perspective_lh(cam.fov_deg * kPi / 180.0f, aspect, cam.near_plane, cam.far_plane);
    const auto vp = WorldScene::mat4_mul(view, proj);

    auto rasterize_tri = [&](const ClipVert& v0, const ClipVert& v1, const ClipVert& v2,
                             const TextureData* tex, bool wrap_u, bool wrap_v,
                             int anim_frames, int anim_idx, bool wireframe, bool alpha_blend,
                             bool weight_alpha = false) {
        ClipVert in[3] = {v0, v1, v2};
        ClipVert clipped[6];
        const int n = clip_near_plane(in, 3, clipped);
        if (n < 3) return;

        for (int t = 1; t + 1 < n; ++t) {
            const ClipVert* tri[3] = {&clipped[0], &clipped[t], &clipped[t + 1]};
            float sx[3], sy[3], sz[3], inv_w[3];
            for (int k = 0; k < 3; ++k) {
                inv_w[k] = 1.0f / std::max(1e-5f, tri[k]->w);
                sx[k] = (tri[k]->x * inv_w[k] * 0.5f + 0.5f) * static_cast<float>(w);
                sy[k] = (0.5f - tri[k]->y * inv_w[k] * 0.5f) * static_cast<float>(h);
                sz[k] = tri[k]->z * inv_w[k];
            }

            if (wireframe) {
                uint8_t r = clamp_u8(tri[0]->r * 255.0f);
                uint8_t g = clamp_u8(tri[0]->g * 255.0f);
                uint8_t b = clamp_u8(tri[0]->b * 255.0f);
                draw_line_2d(color_buf_, depth_buf_, w, h, sx[0], sy[0], sz[0], sx[1], sy[1], sz[1], r, g, b);
                draw_line_2d(color_buf_, depth_buf_, w, h, sx[1], sy[1], sz[1], sx[2], sy[2], sz[2], r, g, b);
                draw_line_2d(color_buf_, depth_buf_, w, h, sx[2], sy[2], sz[2], sx[0], sy[0], sz[0], r, g, b);
                continue;
            }

            const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
            if (std::fabs(area) < 1e-3f) continue;
            const float inv_area = 1.0f / area;

            const int min_x = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
            const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
            const int min_y = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
            const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));

            for (int py = min_y; py <= max_y; ++py) {
                const float cy = py + 0.5f;
                for (int px = min_x; px <= max_x; ++px) {
                    const float cx = px + 0.5f;
                    const float e0 = ((sx[2] - sx[1]) * (cy - sy[1]) - (sy[2] - sy[1]) * (cx - sx[1])) * inv_area;
                    const float e1 = ((sx[0] - sx[2]) * (cy - sy[2]) - (sy[0] - sy[2]) * (cx - sx[2])) * inv_area;
                    const float e2 = 1.0f - e0 - e1;
                    if (e0 < 0.0f || e1 < 0.0f || e2 < 0.0f) continue;

                    const float z = e0 * sz[0] + e1 * sz[1] + e2 * sz[2];
                    if (z < 0.0f || z > 1.0f) continue;
                    const size_t pidx = static_cast<size_t>(py) * w + px;
                    if (z >= depth_buf_[pidx]) continue;

                    const float interp_inv_w = e0 * inv_w[0] + e1 * inv_w[1] + e2 * inv_w[2];
                    const float persp_w = (interp_inv_w > 1e-7f) ? (1.0f / interp_inv_w) : 1.0f;

                    float r = (e0 * tri[0]->r * inv_w[0] + e1 * tri[1]->r * inv_w[1] + e2 * tri[2]->r * inv_w[2]) * persp_w;
                    float g = (e0 * tri[0]->g * inv_w[0] + e1 * tri[1]->g * inv_w[1] + e2 * tri[2]->g * inv_w[2]) * persp_w;
                    float b = (e0 * tri[0]->b * inv_w[0] + e1 * tri[1]->b * inv_w[1] + e2 * tri[2]->b * inv_w[2]) * persp_w;
                    float a = (e0 * tri[0]->a * inv_w[0] + e1 * tri[1]->a * inv_w[1] + e2 * tri[2]->a * inv_w[2]) * persp_w;

                    if (tex) {
                        const float u = (e0 * tri[0]->u * inv_w[0] + e1 * tri[1]->u * inv_w[1] + e2 * tri[2]->u * inv_w[2]) * persp_w;
                        const float v = (e0 * tri[0]->v * inv_w[0] + e1 * tri[1]->v * inv_w[1] + e2 * tri[2]->v * inv_w[2]) * persp_w;
                        float tr, tg, tb, ta;
                        sample_texture(*tex, u, v, wrap_u, wrap_v, bilinear_filter, weight_alpha,
                                       anim_frames, anim_idx, tr, tg, tb, ta);
                        r *= tr; g *= tg; b *= tb; a *= ta;
                    }

                    if (a < (alpha_blend ? 0.02f : 0.5f)) continue;

                    uint8_t out_r = clamp_u8(r * 255.0f);
                    uint8_t out_g = clamp_u8(g * 255.0f);
                    uint8_t out_b = clamp_u8(b * 255.0f);

                    if (alpha_blend && a < 0.99f) {
                        const float inv_a = 1.0f - a;
                        out_r = clamp_u8(out_r * a + color_buf_[4 * pidx + 0] * inv_a);
                        out_g = clamp_u8(out_g * a + color_buf_[4 * pidx + 1] * inv_a);
                        out_b = clamp_u8(out_b * a + color_buf_[4 * pidx + 2] * inv_a);
                    } else {
                        depth_buf_[pidx] = z;
                    }

                    if (use_palette) {
                        const auto q = scene.quantize_to_world_palette(out_r, out_g, out_b);
                        out_r = q.r; out_g = q.g; out_b = q.b;
                    }
                    color_buf_[4 * pidx + 0] = out_r;
                    color_buf_[4 * pidx + 1] = out_g;
                    color_buf_[4 * pidx + 2] = out_b;
                    color_buf_[4 * pidx + 3] = 255;
                }
            }
        }
    };

    // 1. World geometry batches
    const auto& frames = scene.frames();
    const auto& textures = scene.textures();
    const auto& lights = scene.lights();

    for (const auto& batch : scene.batches()) {
        if (batch.frame_index < 0 || static_cast<size_t>(batch.frame_index) >= frames.size()) continue;
        const auto& wm = frames[static_cast<size_t>(batch.frame_index)].world_matrix;
        const auto mvp = WorldScene::mat4_mul(wm, vp);
        const TextureData* tex = (batch.texture_id >= 0 && static_cast<size_t>(batch.texture_id) < textures.size())
            ? &textures[static_cast<size_t>(batch.texture_id)] : nullptr;
        const bool is_wire = (batch.quality == vchat::wdb::kQualityWireframe) || opts_.wireframe_overlay;
        const bool is_lit = (batch.quality >= vchat::wdb::kQualityFlat);
        const bool is_flat = (batch.quality == vchat::wdb::kQualityFlat);
        int anim_idx = 0;
        if (batch.anim_frames > 1 && batch.anim_period > 1e-4) {
            anim_idx = static_cast<int>(elapsed_seconds / batch.anim_period) % batch.anim_frames;
        }

        auto transform_vert = [&](const Vertex& v, bool compute_lit) -> ClipVert {
            ClipVert cv{};
            cv.x = v.x * mvp[0] + v.y * mvp[4] + v.z * mvp[8] + mvp[12];
            cv.y = v.x * mvp[1] + v.y * mvp[5] + v.z * mvp[9] + mvp[13];
            cv.z = v.x * mvp[2] + v.y * mvp[6] + v.z * mvp[10] + mvp[14];
            cv.w = v.x * mvp[3] + v.y * mvp[7] + v.z * mvp[11] + mvp[15];
            cv.u = v.u;
            cv.v = v.v;
            cv.r = v.r; cv.g = v.g; cv.b = v.b; cv.a = v.a;
            if (compute_lit) {
                const float wx = v.x * wm[0] + v.y * wm[4] + v.z * wm[8] + wm[12];
                const float wy = v.x * wm[1] + v.y * wm[5] + v.z * wm[9] + wm[13];
                const float wz = v.x * wm[2] + v.y * wm[6] + v.z * wm[10] + wm[14];
                float wnx = v.nx * wm[0] + v.ny * wm[4] + v.nz * wm[8];
                float wny = v.nx * wm[1] + v.ny * wm[5] + v.nz * wm[9];
                float wnz = v.nx * wm[2] + v.ny * wm[6] + v.nz * wm[10];
                const float nlen = std::sqrt(wnx * wnx + wny * wny + wnz * wnz);
                if (nlen > 1e-5f) { wnx /= nlen; wny /= nlen; wnz /= nlen; }
                float lr, lg, lb;
                eval_lighting(lights, wx, wy, wz, wnx, wny, wnz, lr, lg, lb);
                cv.r *= lr; cv.g *= lg; cv.b *= lb;
            }
            return cv;
        };

        for (size_t i = 0; i + 2 < batch.indices.size(); i += 3) {
            const Vertex& a = batch.vertices[batch.indices[i + 0]];
            const Vertex& b = batch.vertices[batch.indices[i + 1]];
            const Vertex& c = batch.vertices[batch.indices[i + 2]];
            ClipVert ca = transform_vert(a, is_lit && !is_flat);
            ClipVert cb = transform_vert(b, is_lit && !is_flat);
            ClipVert cc = transform_vert(c, is_lit && !is_flat);
            if (is_lit && is_flat) {
                // Flat shading: evaluate lighting once at triangle centroid using face normal.
                const float cx = (a.x + b.x + c.x) / 3.0f;
                const float cy = (a.y + b.y + c.y) / 3.0f;
                const float cz = (a.z + b.z + c.z) / 3.0f;
                const float wx = cx * wm[0] + cy * wm[4] + cz * wm[8] + wm[12];
                const float wy = cx * wm[1] + cy * wm[5] + cz * wm[9] + wm[13];
                const float wz = cx * wm[2] + cy * wm[6] + cz * wm[10] + wm[14];
                float wnx = a.nx * wm[0] + a.ny * wm[4] + a.nz * wm[8];
                float wny = a.nx * wm[1] + a.ny * wm[5] + a.nz * wm[9];
                float wnz = a.nx * wm[2] + a.ny * wm[6] + a.nz * wm[10];
                const float nlen = std::sqrt(wnx * wnx + wny * wny + wnz * wnz);
                if (nlen > 1e-5f) { wnx /= nlen; wny /= nlen; wnz /= nlen; }
                float lr, lg, lb;
                eval_lighting(lights, wx, wy, wz, wnx, wny, wnz, lr, lg, lb);
                ca.r *= lr; ca.g *= lg; ca.b *= lb;
                cb.r *= lr; cb.g *= lg; cb.b *= lb;
                cc.r *= lr; cc.g *= lg; cc.b *= lb;
            }
            const bool blend = tex && tex->is_hd && tex->has_alpha;
            rasterize_tri(ca, cb, cc, tex, batch.wrap_u, batch.wrap_v,
                          batch.anim_frames, anim_idx, is_wire, blend);
        }
    }

    // 2. Camera-facing avatar billboards (sorted back-to-front for clean alpha).
    std::vector<const AvatarBillboard*> sorted_bb;
    sorted_bb.reserve(billboards.size());
    for (const auto& bb : billboards) sorted_bb.push_back(&bb);
    std::sort(sorted_bb.begin(), sorted_bb.end(), [&](const AvatarBillboard* a, const AvatarBillboard* b) {
        const float da = (a->x - cam.x) * (a->x - cam.x) + (a->z - cam.z) * (a->z - cam.z);
        const float db = (b->x - cam.x) * (b->x - cam.x) + (b->z - cam.z) * (b->z - cam.z);
        return da > db;
    });

    // Camera right vector in world space (LH: view column 0)
    const float rx = view[0];
    const float rz = view[8];

    for (const AvatarBillboard* bb : sorted_bb) {
        const AvatarSheet* sheet = scene.get_or_load_avatar(bb->avatar_file);
        if (!sheet) continue;
        const float hw = bb->width * 0.5f;
        const float y_bot = bb->y - bb->height * 0.72f;
        const float y_top = y_bot + bb->height;
        const auto [v0, v1] = sheet->frame_v(bb->frame_index, bilinear_filter);

        auto project_pt = [&](float wx, float wy, float wz, float u, float v) -> ClipVert {
            ClipVert cv{};
            cv.x = wx * vp[0] + wy * vp[4] + wz * vp[8] + vp[12];
            cv.y = wx * vp[1] + wy * vp[5] + wz * vp[9] + vp[13];
            cv.z = wx * vp[2] + wy * vp[6] + wz * vp[10] + vp[14];
            cv.w = wx * vp[3] + wy * vp[7] + wz * vp[11] + vp[15];
            cv.u = u; cv.v = v;
            cv.r = cv.g = cv.b = cv.a = 1.0f;
            return cv;
        };

        const ClipVert bl = project_pt(bb->x - rx * hw, y_bot, bb->z - rz * hw, 0.0f, v1);
        const ClipVert br = project_pt(bb->x + rx * hw, y_bot, bb->z + rz * hw, 1.0f, v1);
        const ClipVert tr = project_pt(bb->x + rx * hw, y_top, bb->z + rz * hw, 1.0f, v0);
        const ClipVert tl = project_pt(bb->x - rx * hw, y_top, bb->z - rz * hw, 0.0f, v0);
        const bool blend = sheet->texture.is_hd || bilinear_filter;
        rasterize_tri(bl, br, tr, &sheet->texture, false, false, 1, 0, false, blend, bilinear_filter);
        rasterize_tri(bl, tr, tl, &sheet->texture, false, false, 1, 0, false, blend, bilinear_filter);
    }
}

void ClassicRenderer::render_frame(WorldScene& scene,
                                   const RenderCamera& cam,
                                   const std::vector<AvatarBillboard>& billboards,
                                   float elapsed_seconds,
                                   ImDrawData* imgui_draw_data) {
    pane_ = {};
#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_ && imgui_draw_data && viewport_.w > 0 && viewport_.h > 0) {
        const auto scale = imgui_draw_data->FramebufferScale;
        const auto& r = viewport_;
        pane_ = {std::round(r.x * scale.x), std::round(r.y * scale.y),
                 std::round(r.w * scale.x), std::round(r.h * scale.y)};
        resize(static_cast<int>(pane_.w), static_cast<int>(pane_.h));
    }
#endif
    render_software(scene, cam, billboards, elapsed_seconds,
                    /*bilinear_filter=*/false,
                    /*use_palette=*/opts_.classic_palette);

    if (!headless_ && sdl_renderer_) present(imgui_draw_data);
}

void ClassicRenderer::draw_panels(ImDrawData* data, SDL_Renderer* renderer) {
#ifdef OPENVCHAT_HAS_IMGUI
    SDL_SetRenderScale(renderer, data->FramebufferScale.x, data->FramebufferScale.y);
    ImGui_ImplSDLRenderer3_RenderDrawData(data, renderer);
    SDL_SetRenderScale(renderer, 1.0f, 1.0f);
#else
    (void)data;
    (void)renderer;
#endif
}

void ClassicRenderer::present(ImDrawData* imgui_draw_data) {
    if (fb_texture_) {
        SDL_UpdateTexture(fb_texture_, nullptr, color_buf_.data(), width_ * 4);
    }
    SDL_RenderClear(sdl_renderer_);
    if (fb_texture_) {
        SDL_RenderTexture(sdl_renderer_, fb_texture_, nullptr, pane_.w > 0 ? &pane_ : nullptr);
    }
    if (imgui_inited_ && imgui_draw_data) draw_panels(imgui_draw_data, sdl_renderer_);
    SDL_RenderPresent(sdl_renderer_);
}

bool ClassicRenderer::readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) {
    if (color_buf_.empty()) return false;
    out_rgba = color_buf_;
    out_w = width_;
    out_h = height_;
    return true;
}

std::unique_ptr<IRenderer> create_classic_renderer() {
    return std::make_unique<ClassicRenderer>();
}

} // namespace openvchat
