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

    /* Pequena aberracao cromatica horizontal nas bordas */
    float dist = abs(uv.x - 0.5) * 2.0;
    float shift = 0.0025 * dist * dist;
    float r = texture(u_scene, vec2(clamp(uv.x + shift, 0.0, 1.0), uv.y)).r;
    vec4 base = texture(u_scene, uv);
    float b = texture(u_scene, vec2(clamp(uv.x - shift, 0.0, 1.0), uv.y)).b;

    vec3 col = vec3(r, base.g, b);

    /* Scanlines sutis animadas */
    float scan = 0.88 + 0.12 * sin(uv.y * pc.viewport_h * 1.35 + pc.time_sec * 3.0);
    col *= scan;

    /* Vinheta suave preservando alpha premultiplicado */
    vec2 vig_uv = uv * (1.0 - uv);
    float vig = clamp(pow(vig_uv.x * vig_uv.y * 18.0, 0.25), 0.35, 1.0);
    col *= vig;

    /* Leve brilho esverdeado estilo monitor phosphor */
    col += vec3(0.0, 0.035, 0.025) * base.a;

    out_color = vec4(col, base.a);
}
