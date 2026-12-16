#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec3 v_world_pos;
layout(location = 3) in vec3 v_world_normal;

layout(set = 2, binding = 0) uniform sampler2D u_tex;

layout(set = 3, binding = 0) uniform FsUniforms {
    vec4 params; // x = use_texture (0/1), y = alpha_cutoff, z = anim_frames (>=1), w = anim_frame_idx
} u;

layout(location = 0) out vec4 out_color;

void main() {
    vec4 col = v_color;
    if (u.params.x > 0.5) {
        vec2 uv = v_uv;
        if (u.params.z > 1.5) {
            uv.y = (u.params.w + clamp(fract(uv.y), 0.001, 0.999)) / u.params.z;
        }
        vec4 tex = texture(u_tex, uv);
        col *= tex;
    }
    if (col.a < u.params.y) {
        discard;
    }
    out_color = col;
}
