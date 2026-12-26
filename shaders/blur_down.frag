#version 450

layout(set = 0, binding = 0) uniform sampler2D u_src;

layout(push_constant) uniform BlurPushConstants {
    vec2  halfpixel; /* 0.5 / dst_extent */
    float offset;    /* raio de amostragem Kawase (ex.: 1.0..2.0) */
    float _pad;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

/* Dual Kawase downsample (5 taps bilineares) */
void main() {
    vec2 hp = pc.halfpixel * pc.offset;
    vec4 sum = texture(u_src, v_uv) * 4.0;
    sum += texture(u_src, v_uv - hp);
    sum += texture(u_src, v_uv + hp);
    sum += texture(u_src, v_uv + vec2(hp.x, -hp.y));
    sum += texture(u_src, v_uv - vec2(hp.x, -hp.y));
    out_color = sum * 0.125;
}
