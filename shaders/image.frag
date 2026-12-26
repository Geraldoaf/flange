#version 450

layout(set = 0, binding = 0) uniform sampler2D u_image;

struct ClipRect {
    vec4 rect;  /* x, y, w, h em pixels */
    vec4 radii; /* TL, TR, BR, BL em pixels */
};

layout(std430, set = 0, binding = 1) readonly buffer ClipBuffer {
    ClipRect clips[];
};

layout(push_constant) uniform PushConstants {
    vec2 viewport_size;
    uint clip_count;
    uint is_srgb;
    uint clip_id;
    uint _pad0;
    uint _pad1;
    uint _pad2;
    vec4 bounds;
    vec4 uv;
    vec4 corner_radii;
    vec4 tint;
} pc;

layout(location = 0) in vec2      v_uv;
layout(location = 1) in vec2      v_local_pos;
layout(location = 2) flat in vec2 v_half_size;
layout(location = 3) flat in vec4 v_radii;
layout(location = 4) in vec2      v_logical_pos;

layout(location = 0) out vec4 out_color;

vec3 srgb_to_linear(vec3 c) {
    vec3 safe_c = max(c, vec3(0.0));
    bvec3 lo = lessThanEqual(safe_c, vec3(0.04045));
    vec3 hi = pow((safe_c + vec3(0.055)) / vec3(1.055), vec3(2.4));
    return mix(hi, safe_c / vec3(12.92), lo);
}

float sd_rounded_box(vec2 p, vec2 b, vec4 r) {
    r.xy = (p.x > 0.0) ? r.xy : r.zw;
    r.x  = (p.y > 0.0) ? r.x  : r.y;
    vec2 q = abs(p) - b + r.x;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r.x;
}

void main() {
    float d = sd_rounded_box(v_local_pos, v_half_size, v_radii);
    float outer_aa = clamp(0.5 - d, 0.0, 1.0);

    if (pc.clip_id > 0u && pc.clip_id < pc.clip_count) {
        ClipRect c = clips[pc.clip_id];
        vec2 half_size = c.rect.zw * 0.5;
        vec2 center = c.rect.xy + half_size;
        vec2 local_p = v_logical_pos - center;
        float max_r = max(min(half_size.x, half_size.y), 0.0);
        /* Reorder (TL, TR, BR, BL) -> IQ (BR, TR, BL, TL) */
        vec4 r = clamp(vec4(c.radii.z, c.radii.y, c.radii.w, c.radii.x), 0.0, max_r);
        float clip_d = sd_rounded_box(local_p, half_size, r);
        outer_aa *= clamp(0.5 - clip_d, 0.0, 1.0);
    }

    if (outer_aa <= 0.0) {
        discard;
    }

    vec4 tex = texture(u_image, v_uv);
    vec3 tint_rgb = (pc.is_srgb != 0u) ? srgb_to_linear(pc.tint.rgb) : pc.tint.rgb;
    vec3 rgb = tex.rgb * tint_rgb;
    float a = tex.a * pc.tint.a * outer_aa;

    out_color = vec4(rgb * a, a);
}
