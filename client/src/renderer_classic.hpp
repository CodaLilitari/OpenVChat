// OpenVChat SDL3 Client — Classic V-Chat Renderer (nearest sampling, world.pal, WDB qualities).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "renderer.hpp"
#include "classic_layout.hpp"

#include <SDL3/SDL_render.h>

namespace openvchat {

class ClassicRenderer : public IRenderer {
public:
    ClassicRenderer() = default;
    ~ClassicRenderer() override;

    const char* backend_name() const override { return "classic (V-Chat software/palette)"; }
    RendererMode mode() const override { return RendererMode::Classic; }

    bool init(SDL_Window* window, int width, int height, bool headless,
              const RenderOptions& opts, std::string* err_out = nullptr) override;
    void shutdown() override;
    void resize(int width, int height) override;
    void set_options(const RenderOptions& opts) override { opts_ = opts; }
    void set_viewport(Pane pane) { viewport_ = pane; }
    void begin_imgui_frame() override;

    void render_frame(WorldScene& scene,
                      const RenderCamera& cam,
                      const std::vector<AvatarBillboard>& billboards,
                      float elapsed_seconds,
                      ImDrawData* imgui_draw_data) override;

    bool readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) override;

    // The classic sidebar uses the same sheet as the 3D view. SDL owns its GPU copy.
    SDL_Texture* portrait(const AvatarSheet& sheet);
    void reset_portrait();

private:
    void render_software(WorldScene& scene,
                         const RenderCamera& cam,
                         const std::vector<AvatarBillboard>& billboards,
                         float elapsed_seconds,
                         bool bilinear_filter,
                         bool use_palette);

    SDL_Window* window_ = nullptr;
    SDL_Renderer* sdl_renderer_ = nullptr;
    SDL_Texture* fb_texture_ = nullptr;
    SDL_Texture* portrait_ = nullptr;
    std::string portrait_key_;
    bool imgui_inited_ = false;
    bool headless_ = false;
    RenderOptions opts_{};
    Pane viewport_{};

    int width_ = 640;
    int height_ = 480;
    std::vector<uint8_t> color_buf_;
    std::vector<float> depth_buf_;

    friend class ModernRenderer;
};

} // namespace openvchat
