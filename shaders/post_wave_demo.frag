#version 450

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_scene;

layout(push_constant) uniform PostPushConstants {
    float viewport_w;
    float viewport_h;
    float time_sec;
    float opacity;
    vec4  cursor;
    vec4  prev_cursor;
    vec4  mouse;
    vec4  area_bounds;
    float cursor_time;
    float password_mode;
    float area_active;
    float _pad;
} pc;

void main() {
    vec2 uv = v_uv;

    /* Onda horizontal sutil */
    float wave = sin(uv.y * 28.0 - pc.time_sec * 3.5) * 0.004;
    uv.x = clamp(uv.x + wave, 0.0, 1.0);

    vec4 base = texture(u_scene, uv);

    /* Tom quente ambar/dourado preservando alpha premultiplicado */
    vec3 col = base.rgb * vec3(1.12, 0.96, 0.78);
    col += vec3(0.055, 0.028, 0.005) * base.a;

    /* Vinheta suave */
    vec2 vig_uv = v_uv * (1.0 - v_uv);
    float vig = clamp(pow(vig_uv.x * vig_uv.y * 16.0, 0.22), 0.45, 1.0);
    col *= vig;

    out_color = vec4(col, base.a);
}
