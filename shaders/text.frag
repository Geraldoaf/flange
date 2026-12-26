#version 450

layout(set = 0, binding = 1) uniform sampler2D u_atlas;

struct ClipRect {
    vec4 rect;  /* x, y, w, h em pixels */
    vec4 radii; /* TL, TR, BR, BL em pixels */
};

layout(std430, set = 0, binding = 2) readonly buffer ClipBuffer {
    ClipRect clips[];
};

layout(set = 0, binding = 3) uniform sampler2D u_color_atlas;

layout(push_constant) uniform PushConstants {
    vec2 viewport_size;
    uint clip_count;
    uint is_srgb;
    uint clip_id;
    uint _pad;
} pc;

layout(location = 0) in vec2      v_uv;
layout(location = 1) flat in vec4 v_color;
layout(location = 2) in vec2      v_logical_pos;

layout(location = 0) out vec4 out_color;

vec3 srgb_to_linear(vec3 c) {
    vec3 safe_c = max(c, vec3(0.0));
    bvec3 lo = lessThanEqual(safe_c, vec3(0.04045));
    vec3 hi = pow((safe_c + vec3(0.055)) / vec3(1.055), vec3(2.4));
    return mix(hi, safe_c / vec3(12.92), lo);
}

/* SDF de retangulo arredondado (Inigo Quilez), r = (BR, TR, BL, TL) */
float sd_rounded_box(vec2 p, vec2 b, vec4 r) {
    r.xy = (p.x > 0.0) ? r.xy : r.zw;
    r.x  = (p.y > 0.0) ? r.x  : r.y;
    vec2 q = abs(p) - b + r.x;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r.x;
}

void main() {
    float clip_aa = 1.0;
    if (pc.clip_id > 0u && pc.clip_id < pc.clip_count) {
        ClipRect c = clips[pc.clip_id];
        vec2 half_size = c.rect.zw * 0.5;
        vec2 center = c.rect.xy + half_size;
        vec2 local_p = v_logical_pos - center;
        float max_r = max(min(half_size.x, half_size.y), 0.0);
        /* Reorder (TL, TR, BR, BL) -> IQ (BR, TR, BL, TL) */
        vec4 r = clamp(vec4(c.radii.z, c.radii.y, c.radii.w, c.radii.x), 0.0, max_r);
        float clip_d = sd_rounded_box(local_p, half_size, r);
        clip_aa = clamp(0.5 - clip_d, 0.0, 1.0);
        if (clip_aa <= 0.0) {
            discard;
        }
    }

    if (v_uv.x >= 1.5) {
        /* Color emoji atlas (premultiplied RGBA8_SRGB, uv.x codificado com +2.0) */
        vec4 c = texture(u_color_atlas, v_uv - vec2(2.0, 0.0));
        out_color = c * (v_color.a * clip_aa);
        return;
    }

    float cov = texture(u_atlas, v_uv).r;
    float a = v_color.a * cov * clip_aa;
    vec3 rgb = (pc.is_srgb != 0u) ? srgb_to_linear(v_color.rgb) : v_color.rgb;
    /* Saida em premultiplied alpha para blend ONE / ONE_MINUS_SRC_ALPHA */
    out_color = vec4(rgb * a, a);
}
