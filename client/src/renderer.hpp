// OpenVChat SDL3 Client — Abstract Renderer Interface (Classic vs Modern SDL3 GPU).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "config.hpp"
#include "scene.hpp"

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct ImDrawData;

namespace openvchat {

struct RenderOptions {
    bool classic_palette = true;
    int msaa_samples = 4;
    bool wireframe_overlay = false;
};

class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual const char* backend_name() const = 0;
    virtual RendererMode mode() const = 0;

    virtual bool init(SDL_Window* window, int width, int height, bool headless,
                      const RenderOptions& opts, std::string* err_out = nullptr) = 0;
    virtual void shutdown() = 0;
    virtual void resize(int width, int height) = 0;
    virtual void set_options(const RenderOptions& opts) = 0;

    // Called once per frame before drawing ImGui widgets.
    virtual void begin_imgui_frame() = 0;

    // Draw the 3D world + avatar billboards + optional ImGui draw data, and present (if windowed).
    virtual void render_frame(WorldScene& scene,
                              const RenderCamera& cam,
                              const std::vector<AvatarBillboard>& billboards,
                              float elapsed_seconds,
                              ImDrawData* imgui_draw_data) = 0;

    // Copy the last rendered 3D framebuffer (RGBA8888, top-down) for screenshots / Lane C agent view.
    virtual bool readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) = 0;
};

// Encode an RGBA8888 buffer as an uncompressed/zlib PNG (32-bit RGBA) for screenshots & Lane C.
std::vector<uint8_t> encode_rgba_png(const uint8_t* rgba, int width, int height);

std::unique_ptr<IRenderer> create_classic_renderer();
std::unique_ptr<IRenderer> create_modern_renderer();

} // namespace openvchat
