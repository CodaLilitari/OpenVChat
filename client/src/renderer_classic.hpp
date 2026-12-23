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
    // The part of the window that shows the world, in the window's own units. Empty: all of it.
    void set_viewport(Pane pane) { viewport_ = pane; }
    void begin_imgui_frame() override;

    void render_frame(WorldScene& scene,
                      const RenderCamera& cam,
                      const std::vector<AvatarBillboard>& billboards,
                      float elapsed_seconds,
                      ImDrawData* imgui_draw_data) override;

    bool readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) override;

    // Draws the window's panels, on screens with several pixels to a point too (Macs, browsers).
    static void draw_panels(ImDrawData* data, SDL_Renderer* renderer);

    // The Classic window shows our own avatar with the same sheet as the world. SDL owns its copy.
    SDL_Texture* portrait(const AvatarSheet& sheet);
    void reset_portrait();

private:
    // Shows what render_software() made, and the panels over it.
    void present(ImDrawData* imgui_draw_data);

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
    SDL_FRect pane_{};                      // the same in pixels, for the frame being drawn

    int width_ = 640;
    int height_ = 480;
    std::vector<uint8_t> color_buf_;
    std::vector<float> depth_buf_;

    friend class ModernRenderer;
};

} // namespace openvchat
