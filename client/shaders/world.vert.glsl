#version 450

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_color;

layout(set = 1, binding = 0) uniform VsUniforms {
    mat4 mvp;
    mat4 model;
    vec4 ambient_color;   // rgb = ambient, w = lighting_enabled (0 or 1)
    vec4 sun_dir;         // xyz = normalized direction toward directional light
    vec4 sun_color;       // rgb = directional light color
    vec4 light_pos[4];    // xyz = point light world pos, w = active (0 or 1)
    vec4 light_col[4];    // rgb = point light color, w = linear attenuation
} u;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec3 v_world_pos;
layout(location = 3) out vec3 v_world_normal;

void main() {
    vec4 world_p = u.model * vec4(in_pos, 1.0);
    gl_Position = u.mvp * vec4(in_pos, 1.0);
    v_uv = in_uv;
    v_world_pos = world_p.xyz;
    vec3 wn = mat3(u.model) * in_normal;
    float len = length(wn);
    v_world_normal = (len > 1e-5) ? (wn / len) : vec3(0.0, 1.0, 0.0);

    if (u.ambient_color.w > 0.5) {
        vec3 lit = u.ambient_color.rgb;
        float ndotl = max(dot(v_world_normal, normalize(u.sun_dir.xyz)), 0.0);
        // Subtle hemisphere wrap so shadowed faces remain legible like V-Chat D3DRM
        float back_fill = max(-dot(v_world_normal, normalize(u.sun_dir.xyz)), 0.0) * 0.15;
        lit += u.sun_color.rgb * (ndotl + back_fill);

        for (int i = 0; i < 4; ++i) {
            if (u.light_pos[i].w > 0.5) {
                vec3 to_l = u.light_pos[i].xyz - world_p.xyz;
                float d = length(to_l);
                vec3 ldir = (d > 1e-4) ? (to_l / d) : vec3(0.0, 1.0, 0.0);
                float atten = 1.0 / (1.0 + u.light_col[i].w * d + 0.002 * d * d);
                float nl = max(dot(v_world_normal, ldir), 0.0);
                lit += u.light_col[i].rgb * (nl * atten);
            }
        }
        v_color = vec4(in_color.rgb * clamp(lit, 0.0, 1.5), in_color.a);
    } else {
        v_color = in_color;
    }
}
