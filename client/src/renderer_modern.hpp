// OpenVChat SDL3 Client — Modern SDL3 GPU API Renderer (linear filtering, MSAA, HD alpha, High-DPI).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "renderer.hpp"
#include "renderer_classic.hpp"

#include <SDL3/SDL_gpu.h>

#include <unordered_map>
#include <vector>

namespace openvchat {

namespace detail {
// nullptr leaves SDL in charge, including any explicit SDL_GPU_DRIVER hint.
constexpr const char* modern_gpu_default(bool on_wine, const char* driver_hint) {
    return on_wine && !driver_hint ? "vulkan" : nullptr;
}
} // namespace detail

class ModernRenderer : public IRenderer {
public:
    ModernRenderer() = default;
    ~ModernRenderer() override;

    const char* backend_name() const override { return backend_label_.c_str(); }
    RendererMode mode() const override { return RendererMode::Modern; }

    bool init(SDL_Window* window, int width, int height, bool headless,
              const RenderOptions& opts, std::string* err_out = nullptr) override;
    void shutdown() override;
    void resize(int width, int height) override;
    void set_options(const RenderOptions& opts) override;
    void begin_imgui_frame() override;

    void render_frame(WorldScene& scene,
                      const RenderCamera& cam,
                      const std::vector<AvatarBillboard>& billboards,
                      float elapsed_seconds,
                      ImDrawData* imgui_draw_data) override;

    bool readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) override;

    bool using_gpu() const { return gpu_ != nullptr; }

private:
    struct GpuBatch {
        SDL_GPUBuffer* vbuf = nullptr;
        SDL_GPUBuffer* ibuf = nullptr;
        uint32_t index_count = 0;
        int frame_index = 0;
        int texture_id = -1;
        uint8_t quality = 3;
        bool wrap_u = false;
        bool wrap_v = false;
        bool has_alpha = false;
        bool is_hd = false;
        int anim_frames = 1;
        double anim_period = 0.0;
    };

    bool init_gpu_pipelines(std::string* err_out);
    void release_world_gpu();
    void release_targets();
    bool recreate_targets(int w, int h);
    void sync_world_gpu(WorldScene& scene);
    SDL_GPUTexture* upload_rgba_texture(const TextureData& tex, bool premultiply = false);
    SDL_GPUTexture* get_or_upload_avatar(const AvatarSheet& sheet);

    SDL_Window* window_ = nullptr;
    SDL_GPUDevice* gpu_ = nullptr;
    SDL_GPUShader* vert_shader_ = nullptr;
    SDL_GPUShader* frag_shader_ = nullptr;
    SDL_GPUGraphicsPipeline* pipe_opaque_ = nullptr;
    SDL_GPUGraphicsPipeline* pipe_alpha_ = nullptr;
    SDL_GPUGraphicsPipeline* pipe_avatar_ = nullptr;
    SDL_GPUGraphicsPipeline* pipe_wire_ = nullptr;
    SDL_GPUSampler* sampler_wrap_ = nullptr;
    SDL_GPUSampler* sampler_clamp_ = nullptr;
    SDL_GPUTexture* white_tex_ = nullptr;

    SDL_GPUTexture* msaa_color_ = nullptr;
    SDL_GPUTexture* offscreen_color_ = nullptr;
    SDL_GPUTexture* depth_tex_ = nullptr;
    SDL_GPUBuffer* billboard_vbuf_ = nullptr;
    SDL_GPUBuffer* billboard_ibuf_ = nullptr;

    SDL_GPUTextureFormat color_format_ = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUSampleCount sample_count_ = SDL_GPU_SAMPLECOUNT_1;

    std::vector<SDL_GPUTexture*> world_textures_;
    std::vector<GpuBatch> world_batches_;
    std::unordered_map<std::string, SDL_GPUTexture*> avatar_textures_;
    uint64_t uploaded_gen_ = 0;

    bool headless_ = false;
    bool imgui_inited_ = false;
    RenderOptions opts_{};
    int width_ = 1280;
    int height_ = 720;
    std::string backend_label_ = "modern (SDL3 GPU)";

    // Software fallback when headless without GPU adapter
    ClassicRenderer sw_fallback_;
};

} // namespace openvchat
