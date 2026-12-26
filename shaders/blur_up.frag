#version 450

layout(set = 0, binding = 0) uniform sampler2D u_src;

layout(push_constant) uniform BlurPushConstants {
    vec2  halfpixel; /* 0.5 / src_extent */
    float offset;    /* raio de amostragem Kawase (ex.: 1.0..2.0) */
    float _pad;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

/* Dual Kawase upsample (8 taps bilineares) */
void main() {
    vec2 hp = pc.halfpixel * pc.offset;
    vec4 sum = vec4(0.0);
    sum += texture(u_src, v_uv + vec2(-hp.x * 2.0, 0.0));
    sum += texture(u_src, v_uv + vec2(-hp.x, hp.y)) * 2.0;
    sum += texture(u_src, v_uv + vec2(0.0, hp.y * 2.0));
    sum += texture(u_src, v_uv + vec2(hp.x, hp.y)) * 2.0;
    sum += texture(u_src, v_uv + vec2(hp.x * 2.0, 0.0));
    sum += texture(u_src, v_uv + vec2(hp.x, -hp.y)) * 2.0;
    sum += texture(u_src, v_uv + vec2(0.0, -hp.y * 2.0));
    sum += texture(u_src, v_uv + vec2(-hp.x, -hp.y)) * 2.0;
    out_color = sum / 12.0;
}
