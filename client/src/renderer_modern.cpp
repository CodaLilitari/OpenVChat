// OpenVChat SDL3 Client — Modern SDL3 GPU API Renderer implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "renderer_modern.hpp"
#include "shaders_embedded.hpp"

#include <SDL3/SDL_hints.h>

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#  include <imgui_impl_sdl3.h>
#  include <imgui_impl_sdlgpu3.h>
#  include <imgui_impl_sdlrenderer3.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <d3dcommon.h>
#endif

namespace openvchat {

namespace {

constexpr float kPi = 3.14159265358979323846f;

bool running_on_wine() {
#ifdef _WIN32
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
#else
    return false;
#endif
}

struct VsUniforms {
    float mvp[16];
    float model[16];
    float ambient_color[4];
    float sun_dir[4];
    float sun_color[4];
    float light_pos[4][4];
    float light_col[4][4];
};

struct FsUniforms {
    float params[4];  // x = use_texture, y = alpha_cutoff, z = 0, w = 0
};

SDL_GPUSampleCount pick_sample_count(SDL_GPUDevice* gpu, SDL_GPUTextureFormat fmt, int requested) {
    if (requested >= 4 && SDL_GPUTextureSupportsSampleCount(gpu, fmt, SDL_GPU_SAMPLECOUNT_4)) {
        return SDL_GPU_SAMPLECOUNT_4;
    }
    if (requested >= 2 && SDL_GPUTextureSupportsSampleCount(gpu, fmt, SDL_GPU_SAMPLECOUNT_2)) {
        return SDL_GPU_SAMPLECOUNT_2;
    }
    return SDL_GPU_SAMPLECOUNT_1;
}

void fill_light_uniforms(const WorldScene& scene, bool lit, VsUniforms& u) {
    float ar = 0, ag = 0, ab = 0;
    bool has_amb = false;
    float sdx = 0.35f, sdy = 0.85f, sdz = 0.40f;
    float sr = 0, sg = 0, sb = 0;
    bool has_sun = false;
    int pcount = 0;

    for (int i = 0; i < 4; ++i) {
        u.light_pos[i][0] = u.light_pos[i][1] = u.light_pos[i][2] = u.light_pos[i][3] = 0.0f;
        u.light_col[i][0] = u.light_col[i][1] = u.light_col[i][2] = u.light_col[i][3] = 0.0f;
    }

    for (const auto& l : scene.lights()) {
        if (l.type == vchat::wdb::kLightAmbient) {
            ar += l.r; ag += l.g; ab += l.b;
            has_amb = true;
        } else if (l.type == vchat::wdb::kLightDirectional && !has_sun) {
            sdx = -l.dx; sdy = -l.dy; sdz = -l.dz;
            sr = l.r; sg = l.g; sb = l.b;
            has_sun = true;
        } else if (pcount < 4) {
            u.light_pos[pcount][0] = l.x;
            u.light_pos[pcount][1] = l.y;
            u.light_pos[pcount][2] = l.z;
            u.light_pos[pcount][3] = 1.0f;
            u.light_col[pcount][0] = l.r;
            u.light_col[pcount][1] = l.g;
            u.light_col[pcount][2] = l.b;
            u.light_col[pcount][3] = std::max(0.01f, l.linear);
            pcount++;
        }
    }
    if (!has_amb) { ar = ag = ab = 0.38f; }
    if (!has_sun && pcount == 0) { sr = sg = sb = 0.65f; }

    u.ambient_color[0] = ar;
    u.ambient_color[1] = ag;
    u.ambient_color[2] = ab;
    u.ambient_color[3] = lit ? 1.0f : 0.0f;
    u.sun_dir[0] = sdx; u.sun_dir[1] = sdy; u.sun_dir[2] = sdz; u.sun_dir[3] = 0.0f;
    u.sun_color[0] = sr; u.sun_color[1] = sg; u.sun_color[2] = sb; u.sun_color[3] = 0.0f;
}

#ifdef _WIN32
bool compile_hlsl_dxbc(const char* source, const char* target, std::vector<uint8_t>& out) {
    using PfnD3DCompile = HRESULT(WINAPI*)(
        LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
    static HMODULE mod = LoadLibraryA("d3dcompiler_47.dll");
    if (!mod) return false;
    auto fn = reinterpret_cast<PfnD3DCompile>(GetProcAddress(mod, "D3DCompile"));
    if (!fn) return false;
    ID3DBlob* code = nullptr;
    ID3DBlob* errs = nullptr;
    HRESULT hr = fn(source, std::strlen(source), "world.hlsl", nullptr, nullptr,
                    "main", target, 0, 0, &code, &errs);
    if (errs) errs->Release();
    if (FAILED(hr) || !code) {
        if (code) code->Release();
        return false;
    }
    const auto* ptr = static_cast<const uint8_t*>(code->GetBufferPointer());
    out.assign(ptr, ptr + code->GetBufferSize());
    code->Release();
    return !out.empty();
}
#endif

} // namespace

ModernRenderer::~ModernRenderer() {
    shutdown();
}

bool ModernRenderer::init(SDL_Window* window, int width, int height, bool headless,
                          const RenderOptions& opts, std::string* err_out) {
    window_ = window;
    headless_ = headless;
    opts_ = opts;
    width_ = std::max(1, width);
    height_ = std::max(1, height);

    SDL_GPUShaderFormat supported = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;
#ifdef _WIN32
    supported |= SDL_GPU_SHADERFORMAT_DXBC;
#endif
    // Wine 10 can create a D3D12 swapchain but crash on the first windowed
    // frame. Prefer Vulkan there and keep the software path if it is absent.
    const char* driver = detail::modern_gpu_default(running_on_wine(), SDL_GetHint(SDL_HINT_GPU_DRIVER));
    gpu_ = SDL_CreateGPUDevice(supported, false, driver);

    if (gpu_) {
        if (!headless_ && window_) {
            if (!SDL_ClaimWindowForGPUDevice(gpu_, window_)) {
                SDL_DestroyGPUDevice(gpu_);
                gpu_ = nullptr;
            }
        }
    }

    if (!gpu_) {
        // Headless CI or system without Vulkan/Metal driver: fall back cleanly to
        // high-resolution bilinear software renderer (no palette quantization).
        backend_label_ = "modern (software fallback)";
        return sw_fallback_.init(window_, width_, height_, headless_, opts_, err_out);
    }

    const char* drv = SDL_GetGPUDeviceDriver(gpu_);
    backend_label_ = std::string("modern (SDL3 GPU: ") + (drv ? drv : "unknown") + ")";
    color_format_ = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    sample_count_ = pick_sample_count(gpu_, color_format_, opts_.msaa_samples);

    if (!init_gpu_pipelines(err_out) || !recreate_targets(width_, height_)) {
        shutdown();
        window_ = window; // shutdown detaches the window; the software UI still needs it.
        backend_label_ = "modern (software fallback)";
        return sw_fallback_.init(window_, width_, height_, headless_, opts_, err_out);
    }

    // Create 1x1 white fallback texture.
    TextureData white;
    white.width = 1;
    white.height = 1;
    white.rgba = {255, 255, 255, 255};
    white_tex_ = upload_rgba_texture(white);

    // Reusable 4-vertex / 6-index dynamic buffer for avatar billboards.
    {
        SDL_GPUBufferCreateInfo vci{};
        vci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        vci.size = sizeof(Vertex) * 4;
        billboard_vbuf_ = SDL_CreateGPUBuffer(gpu_, &vci);

        SDL_GPUBufferCreateInfo ici{};
        ici.usage = SDL_GPU_BUFFERUSAGE_INDEX;
        ici.size = sizeof(uint32_t) * 6;
        billboard_ibuf_ = SDL_CreateGPUBuffer(gpu_, &ici);

        const uint32_t quad_idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_GPUTransferBufferCreateInfo tci{};
        tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tci.size = sizeof(quad_idx);
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu_, &tci);
        if (tb && billboard_ibuf_) {
            void* p = SDL_MapGPUTransferBuffer(gpu_, tb, false);
            std::memcpy(p, quad_idx, sizeof(quad_idx));
            SDL_UnmapGPUTransferBuffer(gpu_, tb);
            SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{tb, 0};
            SDL_GPUBufferRegion dst{billboard_ibuf_, 0, sizeof(quad_idx)};
            SDL_UploadToGPUBuffer(cp, &src, &dst, false);
            SDL_EndGPUCopyPass(cp);
            SDL_SubmitGPUCommandBuffer(cmd);
            SDL_ReleaseGPUTransferBuffer(gpu_, tb);
        }
    }

#ifdef OPENVCHAT_HAS_IMGUI
    if (!headless_ && window_ && ImGui::GetCurrentContext()) {
        ImGui_ImplSDL3_InitForSDLGPU(window_);
        ImGui_ImplSDLGPU3_InitInfo info{};
        info.Device = gpu_;
        info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_, window_);
        info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        ImGui_ImplSDLGPU3_Init(&info);
        imgui_inited_ = true;
    }
#endif
    return true;
}

bool ModernRenderer::init_gpu_pipelines(std::string* err_out) {
    const SDL_GPUShaderFormat fmts = SDL_GetGPUShaderFormats(gpu_);
    SDL_GPUShaderCreateInfo vsi{};
    SDL_GPUShaderCreateInfo fsi{};
    vsi.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    vsi.num_uniform_buffers = 1;
    fsi.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    fsi.num_samplers = 1;
    fsi.num_uniform_buffers = 1;

#ifdef _WIN32
    std::vector<uint8_t> vs_dxbc;
    std::vector<uint8_t> fs_dxbc;
#endif
    if (fmts & SDL_GPU_SHADERFORMAT_SPIRV) {
        vsi.format = SDL_GPU_SHADERFORMAT_SPIRV;
        vsi.code = shaders::kWorldVertSpv;
        vsi.code_size = sizeof(shaders::kWorldVertSpv);
        vsi.entrypoint = "main";
        fsi.format = SDL_GPU_SHADERFORMAT_SPIRV;
        fsi.code = shaders::kWorldFragSpv;
        fsi.code_size = sizeof(shaders::kWorldFragSpv);
        fsi.entrypoint = "main";
    } else if (fmts & SDL_GPU_SHADERFORMAT_MSL) {
        vsi.format = SDL_GPU_SHADERFORMAT_MSL;
        vsi.code = reinterpret_cast<const Uint8*>(shaders::kWorldVertMsl);
        vsi.code_size = std::strlen(shaders::kWorldVertMsl);
        vsi.entrypoint = "main0";
        fsi.format = SDL_GPU_SHADERFORMAT_MSL;
        fsi.code = reinterpret_cast<const Uint8*>(shaders::kWorldFragMsl);
        fsi.code_size = std::strlen(shaders::kWorldFragMsl);
        fsi.entrypoint = "main0";
#ifdef _WIN32
    } else if ((fmts & SDL_GPU_SHADERFORMAT_DXBC) &&
               compile_hlsl_dxbc(shaders::kWorldVertHlsl, "vs_5_1", vs_dxbc) &&
               compile_hlsl_dxbc(shaders::kWorldFragHlsl, "ps_5_1", fs_dxbc)) {
        vsi.format = SDL_GPU_SHADERFORMAT_DXBC;
        vsi.code = vs_dxbc.data();
        vsi.code_size = vs_dxbc.size();
        vsi.entrypoint = "main";
        fsi.format = SDL_GPU_SHADERFORMAT_DXBC;
        fsi.code = fs_dxbc.data();
        fsi.code_size = fs_dxbc.size();
        fsi.entrypoint = "main";
#endif
    } else {
        if (err_out) *err_out = "SDL3 GPU device supports no embedded shader format";
        return false;
    }

    vert_shader_ = SDL_CreateGPUShader(gpu_, &vsi);
    frag_shader_ = SDL_CreateGPUShader(gpu_, &fsi);
    if (!vert_shader_ || !frag_shader_) {
        if (err_out) *err_out = std::string("SDL_CreateGPUShader failed: ") + SDL_GetError();
        return false;
    }

    SDL_GPUVertexBufferDescription vbd{};
    vbd.slot = 0;
    vbd.pitch = sizeof(Vertex);
    vbd.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    SDL_GPUVertexAttribute attrs[4]{};
    attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, x)};
    attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, nx)};
    attrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, u)};
    attrs[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, r)};

    auto make_pipeline = [&](bool alpha_blend, bool wire, bool premultiplied = false) -> SDL_GPUGraphicsPipeline* {
        SDL_GPUColorTargetDescription ctd{};
        ctd.format = color_format_;
        if (alpha_blend) {
            ctd.blend_state.enable_blend = true;
            ctd.blend_state.src_color_blendfactor =
                premultiplied ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ctd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        }

        SDL_GPUGraphicsPipelineCreateInfo pci{};
        pci.vertex_shader = vert_shader_;
        pci.fragment_shader = frag_shader_;
        pci.vertex_input_state.vertex_buffer_descriptions = &vbd;
        pci.vertex_input_state.num_vertex_buffers = 1;
        pci.vertex_input_state.vertex_attributes = attrs;
        pci.vertex_input_state.num_vertex_attributes = 4;
        pci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pci.rasterizer_state.fill_mode = wire ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL;
        pci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;  // V-Chat worlds often have double-sided panels
        pci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
        pci.multisample_state.sample_count = sample_count_;
        pci.depth_stencil_state.enable_depth_test = true;
        pci.depth_stencil_state.enable_depth_write = !alpha_blend;
        pci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        pci.target_info.num_color_targets = 1;
        pci.target_info.color_target_descriptions = &ctd;
        pci.target_info.has_depth_stencil_target = true;
        pci.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        return SDL_CreateGPUGraphicsPipeline(gpu_, &pci);
    };

    pipe_opaque_ = make_pipeline(false, false);
    pipe_alpha_ = make_pipeline(true, false);
    pipe_avatar_ = make_pipeline(true, false, true);
    pipe_wire_ = make_pipeline(false, true);
    if (!pipe_opaque_ || !pipe_alpha_ || !pipe_avatar_) {
        if (err_out) *err_out = std::string("SDL_CreateGPUGraphicsPipeline failed: ") + SDL_GetError();
        return false;
    }

    SDL_GPUSamplerCreateInfo sci{};
    sci.min_filter = SDL_GPU_FILTER_LINEAR;
    sci.mag_filter = SDL_GPU_FILTER_LINEAR;
    sci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sci.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sci.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler_wrap_ = SDL_CreateGPUSampler(gpu_, &sci);

    sci.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_clamp_ = SDL_CreateGPUSampler(gpu_, &sci);
    return sampler_wrap_ && sampler_clamp_;
}

void ModernRenderer::release_targets() {
    if (!gpu_) return;
    if (msaa_color_) { SDL_ReleaseGPUTexture(gpu_, msaa_color_); msaa_color_ = nullptr; }
    if (offscreen_color_) { SDL_ReleaseGPUTexture(gpu_, offscreen_color_); offscreen_color_ = nullptr; }
    if (depth_tex_) { SDL_ReleaseGPUTexture(gpu_, depth_tex_); depth_tex_ = nullptr; }
}

bool ModernRenderer::recreate_targets(int w, int h) {
    release_targets();
    width_ = std::max(1, w);
    height_ = std::max(1, h);

    SDL_GPUTextureCreateInfo oci{};
    oci.type = SDL_GPU_TEXTURETYPE_2D;
    oci.format = color_format_;
    oci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    oci.width = static_cast<Uint32>(width_);
    oci.height = static_cast<Uint32>(height_);
    oci.layer_count_or_depth = 1;
    oci.num_levels = 1;
    oci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    offscreen_color_ = SDL_CreateGPUTexture(gpu_, &oci);

    if (sample_count_ != SDL_GPU_SAMPLECOUNT_1) {
        SDL_GPUTextureCreateInfo mci = oci;
        mci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        mci.sample_count = sample_count_;
        msaa_color_ = SDL_CreateGPUTexture(gpu_, &mci);
    }

    SDL_GPUTextureCreateInfo dci{};
    dci.type = SDL_GPU_TEXTURETYPE_2D;
    dci.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    dci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    dci.width = static_cast<Uint32>(width_);
    dci.height = static_cast<Uint32>(height_);
    dci.layer_count_or_depth = 1;
    dci.num_levels = 1;
    dci.sample_count = sample_count_;
    depth_tex_ = SDL_CreateGPUTexture(gpu_, &dci);

    return offscreen_color_ && depth_tex_ &&
           (sample_count_ == SDL_GPU_SAMPLECOUNT_1 || msaa_color_ != nullptr);
}

void ModernRenderer::release_world_gpu() {
    if (!gpu_) return;
    for (auto& b : world_batches_) {
        if (b.vbuf) SDL_ReleaseGPUBuffer(gpu_, b.vbuf);
        if (b.ibuf) SDL_ReleaseGPUBuffer(gpu_, b.ibuf);
    }
    world_batches_.clear();
    for (auto* t : world_textures_) {
        if (t) SDL_ReleaseGPUTexture(gpu_, t);
    }
    world_textures_.clear();
    uploaded_gen_ = 0;
}

void ModernRenderer::shutdown() {
    if (!gpu_) {
        sw_fallback_.shutdown();
        return;
    }
    SDL_WaitForGPUIdle(gpu_);
#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_) {
        ImGui_ImplSDLGPU3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        imgui_inited_ = false;
    }
#endif
    release_world_gpu();
    for (auto& [_, t] : avatar_textures_) {
        if (t) SDL_ReleaseGPUTexture(gpu_, t);
    }
    avatar_textures_.clear();
    release_targets();
    if (billboard_vbuf_) { SDL_ReleaseGPUBuffer(gpu_, billboard_vbuf_); billboard_vbuf_ = nullptr; }
    if (billboard_ibuf_) { SDL_ReleaseGPUBuffer(gpu_, billboard_ibuf_); billboard_ibuf_ = nullptr; }
    if (white_tex_) { SDL_ReleaseGPUTexture(gpu_, white_tex_); white_tex_ = nullptr; }
    if (sampler_wrap_) { SDL_ReleaseGPUSampler(gpu_, sampler_wrap_); sampler_wrap_ = nullptr; }
    if (sampler_clamp_) { SDL_ReleaseGPUSampler(gpu_, sampler_clamp_); sampler_clamp_ = nullptr; }
    if (pipe_opaque_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_opaque_); pipe_opaque_ = nullptr; }
    if (pipe_alpha_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_alpha_); pipe_alpha_ = nullptr; }
    if (pipe_avatar_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_avatar_); pipe_avatar_ = nullptr; }
    if (pipe_wire_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_wire_); pipe_wire_ = nullptr; }
    if (vert_shader_) { SDL_ReleaseGPUShader(gpu_, vert_shader_); vert_shader_ = nullptr; }
    if (frag_shader_) { SDL_ReleaseGPUShader(gpu_, frag_shader_); frag_shader_ = nullptr; }
    if (!headless_ && window_) {
        SDL_ReleaseWindowFromGPUDevice(gpu_, window_);
    }
    SDL_DestroyGPUDevice(gpu_);
    gpu_ = nullptr;
    window_ = nullptr;
}

void ModernRenderer::resize(int width, int height) {
    if (!gpu_) {
        sw_fallback_.resize(width, height);
        return;
    }
    width = std::max(1, width);
    height = std::max(1, height);
    if (width == width_ && height == height_) return;
    SDL_WaitForGPUIdle(gpu_);
    recreate_targets(width, height);
}

void ModernRenderer::set_options(const RenderOptions& opts) {
    const bool msaa_changed = (opts.msaa_samples != opts_.msaa_samples);
    opts_ = opts;
    if (!gpu_) {
        sw_fallback_.set_options(opts);
        return;
    }
    if (msaa_changed) {
        const SDL_GPUSampleCount next = pick_sample_count(gpu_, color_format_, opts_.msaa_samples);
        if (next != sample_count_) {
            SDL_WaitForGPUIdle(gpu_);
            sample_count_ = next;
            if (pipe_opaque_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_opaque_); pipe_opaque_ = nullptr; }
            if (pipe_alpha_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_alpha_); pipe_alpha_ = nullptr; }
            if (pipe_avatar_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_avatar_); pipe_avatar_ = nullptr; }
            if (pipe_wire_) { SDL_ReleaseGPUGraphicsPipeline(gpu_, pipe_wire_); pipe_wire_ = nullptr; }
            if (vert_shader_) { SDL_ReleaseGPUShader(gpu_, vert_shader_); vert_shader_ = nullptr; }
            if (frag_shader_) { SDL_ReleaseGPUShader(gpu_, frag_shader_); frag_shader_ = nullptr; }
            if (sampler_wrap_) { SDL_ReleaseGPUSampler(gpu_, sampler_wrap_); sampler_wrap_ = nullptr; }
            if (sampler_clamp_) { SDL_ReleaseGPUSampler(gpu_, sampler_clamp_); sampler_clamp_ = nullptr; }
            init_gpu_pipelines(nullptr);
            recreate_targets(width_, height_);
        }
    }
}

void ModernRenderer::begin_imgui_frame() {
    if (!gpu_) {
        sw_fallback_.begin_imgui_frame();
        return;
    }
#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_) {
        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
    }
#endif
}

SDL_GPUTexture* ModernRenderer::upload_rgba_texture(const TextureData& tex, bool premultiply) {
    if (!gpu_ || tex.width <= 0 || tex.height <= 0 || tex.rgba.empty()) return nullptr;
    SDL_GPUTextureCreateInfo tci{};
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = static_cast<Uint32>(tex.width);
    tci.height = static_cast<Uint32>(tex.height);
    tci.layer_count_or_depth = 1;
    tci.num_levels = 1;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* gtex = SDL_CreateGPUTexture(gpu_, &tci);
    if (!gtex) return nullptr;

    SDL_GPUTransferBufferCreateInfo tbci{};
    tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbci.size = static_cast<Uint32>(tex.rgba.size());
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu_, &tbci);
    if (!tb) {
        SDL_ReleaseGPUTexture(gpu_, gtex);
        return nullptr;
    }
    auto* ptr = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu_, tb, false));
    if (!ptr) {
        SDL_ReleaseGPUTransferBuffer(gpu_, tb);
        SDL_ReleaseGPUTexture(gpu_, gtex);
        return nullptr;
    }
    if (premultiply) {
        // Remove color-key green before the sampler mixes neighboring pixels.
        // Keep the decoded sheet intact for nearest-filtered Classic rendering.
        for (size_t i = 0; i < tex.rgba.size(); i += 4) {
            const auto alpha = tex.rgba[i+3];
            for (size_t c = i; c < i+3; ++c) {
                ptr[c] = static_cast<uint8_t>((tex.rgba[c] * alpha + 127) / 255);
            }
            ptr[i+3] = alpha;
        }
    } else {
        std::memcpy(ptr, tex.rgba.data(), tex.rgba.size());
    }
    SDL_UnmapGPUTransferBuffer(gpu_, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = tb;
    src.pixels_per_row = static_cast<Uint32>(tex.width);
    src.rows_per_layer = static_cast<Uint32>(tex.height);
    SDL_GPUTextureRegion dst{};
    dst.texture = gtex;
    dst.w = static_cast<Uint32>(tex.width);
    dst.h = static_cast<Uint32>(tex.height);
    dst.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(gpu_, tb);
    return gtex;
}

void ModernRenderer::sync_world_gpu(WorldScene& scene) {
    if (uploaded_gen_ == scene.upload_generation()) return;
    SDL_WaitForGPUIdle(gpu_);
    release_world_gpu();
    for (auto& entry : avatar_textures_)
        if (entry.second) SDL_ReleaseGPUTexture(gpu_, entry.second);
    avatar_textures_.clear();

    const auto& textures = scene.textures();
    world_textures_.reserve(textures.size());
    for (const auto& t : textures) {
        world_textures_.push_back(upload_rgba_texture(t));
    }

    for (const auto& b : scene.batches()) {
        if (b.vertices.empty() || b.indices.empty()) continue;
        GpuBatch gb;
        gb.index_count = static_cast<uint32_t>(b.indices.size());
        gb.frame_index = b.frame_index;
        gb.texture_id = b.texture_id;
        gb.quality = b.quality;
        gb.wrap_u = b.wrap_u;
        gb.wrap_v = b.wrap_v;
        gb.anim_frames = b.anim_frames;
        gb.anim_period = b.anim_period;
        if (b.texture_id >= 0 && static_cast<size_t>(b.texture_id) < textures.size()) {
            gb.has_alpha = textures[static_cast<size_t>(b.texture_id)].has_alpha;
            gb.is_hd = textures[static_cast<size_t>(b.texture_id)].is_hd;
        }

        const uint32_t vsize = static_cast<uint32_t>(b.vertices.size() * sizeof(Vertex));
        const uint32_t isize = static_cast<uint32_t>(b.indices.size() * sizeof(uint32_t));
        SDL_GPUBufferCreateInfo vci{SDL_GPU_BUFFERUSAGE_VERTEX, vsize, 0};
        SDL_GPUBufferCreateInfo ici{SDL_GPU_BUFFERUSAGE_INDEX, isize, 0};
        gb.vbuf = SDL_CreateGPUBuffer(gpu_, &vci);
        gb.ibuf = SDL_CreateGPUBuffer(gpu_, &ici);

        SDL_GPUTransferBufferCreateInfo tci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, vsize + isize, 0};
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu_, &tci);
        if (tb && gb.vbuf && gb.ibuf) {
            auto* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(gpu_, tb, false));
            std::memcpy(p, b.vertices.data(), vsize);
            std::memcpy(p + vsize, b.indices.data(), isize);
            SDL_UnmapGPUTransferBuffer(gpu_, tb);

            SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation vs{tb, 0};
            SDL_GPUBufferRegion vd{gb.vbuf, 0, vsize};
            SDL_UploadToGPUBuffer(cp, &vs, &vd, false);
            SDL_GPUTransferBufferLocation is{tb, vsize};
            SDL_GPUBufferRegion id{gb.ibuf, 0, isize};
            SDL_UploadToGPUBuffer(cp, &is, &id, false);
            SDL_EndGPUCopyPass(cp);
            SDL_SubmitGPUCommandBuffer(cmd);
            SDL_ReleaseGPUTransferBuffer(gpu_, tb);
            world_batches_.push_back(gb);
        } else {
            if (tb) SDL_ReleaseGPUTransferBuffer(gpu_, tb);
            if (gb.vbuf) SDL_ReleaseGPUBuffer(gpu_, gb.vbuf);
            if (gb.ibuf) SDL_ReleaseGPUBuffer(gpu_, gb.ibuf);
        }
    }
    uploaded_gen_ = scene.upload_generation();
}

SDL_GPUTexture* ModernRenderer::get_or_upload_avatar(const AvatarSheet& sheet) {
    auto it = avatar_textures_.find(sheet.key);
    if (it != avatar_textures_.end()) return it->second;
    SDL_GPUTexture* gtex = upload_rgba_texture(sheet.texture, /*premultiply=*/true);
    // The shared white texture has a separate lifetime; never release it as an avatar.
    if (!gtex) return white_tex_;
    avatar_textures_[sheet.key] = gtex;
    return gtex;
}

void ModernRenderer::render_frame(WorldScene& scene,
                                  const RenderCamera& cam,
                                  const std::vector<AvatarBillboard>& billboards,
                                  float elapsed_seconds,
                                  ImDrawData* imgui_draw_data) {
    if (!gpu_) {
        sw_fallback_.render_software(scene, cam, billboards, elapsed_seconds,
                                     /*bilinear_filter=*/true, /*use_palette=*/false);
        if (!headless_ && sw_fallback_.sdl_renderer_) {
            if (sw_fallback_.fb_texture_) {
                SDL_SetTextureScaleMode(sw_fallback_.fb_texture_, SDL_SCALEMODE_LINEAR);
                SDL_UpdateTexture(sw_fallback_.fb_texture_, nullptr,
                                  sw_fallback_.color_buf_.data(), sw_fallback_.width_ * 4);
            }
            SDL_RenderClear(sw_fallback_.sdl_renderer_);
            if (sw_fallback_.fb_texture_) {
                SDL_RenderTexture(sw_fallback_.sdl_renderer_, sw_fallback_.fb_texture_, nullptr, nullptr);
            }
#ifdef OPENVCHAT_HAS_IMGUI
            if (sw_fallback_.imgui_inited_ && imgui_draw_data) {
                ImGui_ImplSDLRenderer3_RenderDrawData(imgui_draw_data, sw_fallback_.sdl_renderer_);
            }
#endif
            SDL_RenderPresent(sw_fallback_.sdl_renderer_);
        }
        return;
    }

    sync_world_gpu(scene);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
    if (!cmd) return;

    SDL_GPUTexture* swap_tex = nullptr;
    Uint32 swap_w = 0, swap_h = 0;
    if (!headless_ && window_) {
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swap_tex, &swap_w, &swap_h)) {
            SDL_CancelGPUCommandBuffer(cmd);
            return;
        }
        if (swap_tex && swap_w > 0 && swap_h > 0 &&
            (static_cast<int>(swap_w) != width_ || static_cast<int>(swap_h) != height_)) {
            recreate_targets(static_cast<int>(swap_w), static_cast<int>(swap_h));
        }
    }

#ifdef OPENVCHAT_HAS_IMGUI
    if (imgui_inited_ && imgui_draw_data && swap_tex) {
        ImGui_ImplSDLGPU3_PrepareDrawData(imgui_draw_data, cmd);
    }
#else
    (void)imgui_draw_data;
#endif

    // Upload billboard quads ahead of render pass if any avatars exist.
    std::vector<const AvatarBillboard*> sorted_bb;
    std::vector<SDL_GPUTexture*> bb_textures;
    for (const auto& bb : billboards) sorted_bb.push_back(&bb);
    std::sort(sorted_bb.begin(), sorted_bb.end(), [&](const AvatarBillboard* a, const AvatarBillboard* b) {
        const float da = (a->x - cam.x) * (a->x - cam.x) + (a->z - cam.z) * (a->z - cam.z);
        const float db = (b->x - cam.x) * (b->x - cam.x) + (b->z - cam.z) * (b->z - cam.z);
        return da > db;
    });

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const auto view = WorldScene::mat4_look_at_lh(cam);
    const auto proj = WorldScene::mat4_perspective_lh(cam.fov_deg * kPi / 180.0f, aspect, cam.near_plane, cam.far_plane);
    const auto vp = WorldScene::mat4_mul(view, proj);
    const float rx = view[0];
    const float rz = view[8];

    // Build all billboard vertices into a single temporary upload buffer.
    SDL_GPUBuffer* frame_bb_vbuf = nullptr;
    if (!sorted_bb.empty()) {
        bb_textures.reserve(sorted_bb.size());
        std::vector<Vertex> bb_verts;
        bb_verts.reserve(sorted_bb.size() * 4);
        for (const AvatarBillboard* bb : sorted_bb) {
            const AvatarSheet* sheet = scene.get_or_load_avatar(bb->avatar_file);
            bb_textures.push_back(sheet ? get_or_upload_avatar(*sheet) : white_tex_);
            const float hw = bb->width * 0.5f;
            const float y_bot = bb->y - bb->height * 0.72f;
            const float y_top = y_bot + bb->height;
            const auto [v0, v1] = sheet ? sheet->frame_v(bb->frame_index, true)
                                        : std::array<float, 2>{0.0f, 1.0f};
            bb_verts.push_back({bb->x - rx * hw, y_bot, bb->z - rz * hw, 0, 1, 0, 0.0f, v1, 1, 1, 1, 1});
            bb_verts.push_back({bb->x + rx * hw, y_bot, bb->z + rz * hw, 0, 1, 0, 1.0f, v1, 1, 1, 1, 1});
            bb_verts.push_back({bb->x + rx * hw, y_top, bb->z + rz * hw, 0, 1, 0, 1.0f, v0, 1, 1, 1, 1});
            bb_verts.push_back({bb->x - rx * hw, y_top, bb->z - rz * hw, 0, 1, 0, 0.0f, v0, 1, 1, 1, 1});
        }
        const uint32_t sz = static_cast<uint32_t>(bb_verts.size() * sizeof(Vertex));
        SDL_GPUBufferCreateInfo bci{SDL_GPU_BUFFERUSAGE_VERTEX, sz, 0};
        frame_bb_vbuf = SDL_CreateGPUBuffer(gpu_, &bci);
        SDL_GPUTransferBufferCreateInfo tci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, sz, 0};
        SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu_, &tci);
        if (tb && frame_bb_vbuf) {
            void* p = SDL_MapGPUTransferBuffer(gpu_, tb, false);
            std::memcpy(p, bb_verts.data(), sz);
            SDL_UnmapGPUTransferBuffer(gpu_, tb);
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{tb, 0};
            SDL_GPUBufferRegion dst{frame_bb_vbuf, 0, sz};
            SDL_UploadToGPUBuffer(cp, &src, &dst, false);
            SDL_EndGPUCopyPass(cp);
            SDL_ReleaseGPUTransferBuffer(gpu_, tb);
        }
    }

    // Begin 3D render pass (into MSAA target resolving to offscreen_color_, or directly to offscreen_color_).
    const uint32_t bg = scene.background_argb();
    SDL_GPUColorTargetInfo cti{};
    cti.texture = (sample_count_ != SDL_GPU_SAMPLECOUNT_1) ? msaa_color_ : offscreen_color_;
    cti.clear_color = {
        static_cast<float>((bg >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((bg >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(bg & 0xFFu) / 255.0f,
        1.0f
    };
    cti.load_op = SDL_GPU_LOADOP_CLEAR;
    if (sample_count_ != SDL_GPU_SAMPLECOUNT_1) {
        cti.store_op = SDL_GPU_STOREOP_RESOLVE;
        cti.resolve_texture = offscreen_color_;
    } else {
        cti.store_op = SDL_GPU_STOREOP_STORE;
    }

    SDL_GPUDepthStencilTargetInfo dsti{};
    dsti.texture = depth_tex_;
    dsti.clear_depth = 1.0f;
    dsti.load_op = SDL_GPU_LOADOP_CLEAR;
    dsti.store_op = SDL_GPU_STOREOP_DONT_CARE;

    SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dsti);
    const auto& frames = scene.frames();

    // Draw opaque batches first, then alpha-blended HD batches.
    for (int pass = 0; pass < 2; ++pass) {
        const bool alpha_pass = (pass == 1);
        for (const auto& gb : world_batches_) {
            const bool is_blend = gb.is_hd && gb.has_alpha;
            if (is_blend != alpha_pass) continue;
            if (gb.frame_index < 0 || static_cast<size_t>(gb.frame_index) >= frames.size()) continue;

            const bool is_wire = (gb.quality == vchat::wdb::kQualityWireframe) || opts_.wireframe_overlay;
            SDL_GPUGraphicsPipeline* pipe = is_wire && pipe_wire_
                ? pipe_wire_
                : (alpha_pass ? pipe_alpha_ : pipe_opaque_);
            SDL_BindGPUGraphicsPipeline(rp, pipe);

            const auto& wm = frames[static_cast<size_t>(gb.frame_index)].world_matrix;
            const auto mvp = WorldScene::mat4_mul(wm, vp);
            VsUniforms vsu{};
            std::memcpy(vsu.mvp, mvp.data(), sizeof(vsu.mvp));
            std::memcpy(vsu.model, wm.data(), sizeof(vsu.model));
            fill_light_uniforms(scene, gb.quality >= vchat::wdb::kQualityFlat, vsu);
            SDL_PushGPUVertexUniformData(cmd, 0, &vsu, sizeof(vsu));

            SDL_GPUTexture* gtex = white_tex_;
            bool has_tex = false;
            if (gb.texture_id >= 0 && static_cast<size_t>(gb.texture_id) < world_textures_.size() &&
                world_textures_[static_cast<size_t>(gb.texture_id)]) {
                gtex = world_textures_[static_cast<size_t>(gb.texture_id)];
                has_tex = true;
            }
            FsUniforms fsu{};
            fsu.params[0] = has_tex ? 1.0f : 0.0f;
            fsu.params[1] = alpha_pass ? 0.02f : 0.5f;
            int anim_idx = 0;
            if (gb.anim_frames > 1 && gb.anim_period > 1e-4) {
                anim_idx = static_cast<int>(elapsed_seconds / gb.anim_period) % gb.anim_frames;
            }
            fsu.params[2] = static_cast<float>(gb.anim_frames);
            fsu.params[3] = static_cast<float>(anim_idx);
            SDL_PushGPUFragmentUniformData(cmd, 0, &fsu, sizeof(fsu));

            SDL_GPUTextureSamplerBinding tsb{gtex, (gb.wrap_u || gb.wrap_v) ? sampler_wrap_ : sampler_clamp_};
            SDL_BindGPUFragmentSamplers(rp, 0, &tsb, 1);

            SDL_GPUBufferBinding vb{gb.vbuf, 0};
            SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
            SDL_GPUBufferBinding ib{gb.ibuf, 0};
            SDL_BindGPUIndexBuffer(rp, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(rp, gb.index_count, 1, 0, 0, 0);
        }
    }

    // Draw camera-facing avatar billboards with alpha blending.
    if (frame_bb_vbuf && billboard_ibuf_) {
        SDL_BindGPUGraphicsPipeline(rp, pipe_avatar_);
        VsUniforms vsu{};
        const auto ident = WorldScene::mat4_identity();
        std::memcpy(vsu.mvp, vp.data(), sizeof(vsu.mvp));
        std::memcpy(vsu.model, ident.data(), sizeof(vsu.model));
        fill_light_uniforms(scene, false, vsu);
        SDL_PushGPUVertexUniformData(cmd, 0, &vsu, sizeof(vsu));

        FsUniforms fsu{};
        fsu.params[0] = 1.0f;
        fsu.params[1] = 0.05f;
        fsu.params[2] = 1.0f;
        fsu.params[3] = 0.0f;
        SDL_PushGPUFragmentUniformData(cmd, 0, &fsu, sizeof(fsu));

        SDL_GPUBufferBinding ib{billboard_ibuf_, 0};
        SDL_BindGPUIndexBuffer(rp, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);

        for (size_t i = 0; i < sorted_bb.size(); ++i) {
            SDL_GPUTextureSamplerBinding tsb{bb_textures[i], sampler_clamp_};
            SDL_BindGPUFragmentSamplers(rp, 0, &tsb, 1);
            SDL_GPUBufferBinding vb{frame_bb_vbuf, static_cast<Uint32>(i * 4 * sizeof(Vertex))};
            SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
            SDL_DrawGPUIndexedPrimitives(rp, 6, 1, 0, 0, 0);
        }
    }

    SDL_EndGPURenderPass(rp);

    // Blit offscreen 3D frame to window swapchain and draw Dear ImGui overlay.
    if (swap_tex) {
        SDL_GPUBlitInfo bi{};
        bi.source.texture = offscreen_color_;
        bi.source.w = static_cast<Uint32>(width_);
        bi.source.h = static_cast<Uint32>(height_);
        bi.destination.texture = swap_tex;
        bi.destination.w = swap_w;
        bi.destination.h = swap_h;
        bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
        bi.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cmd, &bi);

#ifdef OPENVCHAT_HAS_IMGUI
        if (imgui_inited_ && imgui_draw_data) {
            SDL_GPUColorTargetInfo ui_cti{};
            ui_cti.texture = swap_tex;
            ui_cti.load_op = SDL_GPU_LOADOP_LOAD;
            ui_cti.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* ui_rp = SDL_BeginGPURenderPass(cmd, &ui_cti, 1, nullptr);
            ImGui_ImplSDLGPU3_RenderDrawData(imgui_draw_data, cmd, ui_rp);
            SDL_EndGPURenderPass(ui_rp);
        }
#endif
    }

    SDL_SubmitGPUCommandBuffer(cmd);
    if (frame_bb_vbuf) {
        SDL_ReleaseGPUBuffer(gpu_, frame_bb_vbuf);
    }
}

bool ModernRenderer::readback_rgba(std::vector<uint8_t>& out_rgba, int& out_w, int& out_h) {
    if (!gpu_) {
        return sw_fallback_.readback_rgba(out_rgba, out_w, out_h);
    }
    if (!offscreen_color_ || width_ <= 0 || height_ <= 0) return false;
    const uint32_t byte_size = static_cast<uint32_t>(width_) * static_cast<uint32_t>(height_) * 4u;
    SDL_GPUTransferBufferCreateInfo tci{};
    tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    tci.size = byte_size;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(gpu_, &tci);
    if (!tb) return false;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src{};
    src.texture = offscreen_color_;
    src.w = static_cast<Uint32>(width_);
    src.h = static_cast<Uint32>(height_);
    src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = tb;
    dst.pixels_per_row = static_cast<Uint32>(width_);
    dst.rows_per_layer = static_cast<Uint32>(height_);
    SDL_DownloadFromGPUTexture(cp, &src, &dst);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence) {
        SDL_WaitForGPUFences(gpu_, true, &fence, 1);
        SDL_ReleaseGPUFence(gpu_, fence);
    } else {
        SDL_WaitForGPUIdle(gpu_);
    }

    void* ptr = SDL_MapGPUTransferBuffer(gpu_, tb, false);
    if (!ptr) {
        SDL_ReleaseGPUTransferBuffer(gpu_, tb);
        return false;
    }
    out_rgba.resize(byte_size);
    std::memcpy(out_rgba.data(), ptr, byte_size);
    SDL_UnmapGPUTransferBuffer(gpu_, tb);
    SDL_ReleaseGPUTransferBuffer(gpu_, tb);
    out_w = width_;
    out_h = height_;
    return true;
}

std::unique_ptr<IRenderer> create_modern_renderer() {
    return std::make_unique<ModernRenderer>();
}

} // namespace openvchat
