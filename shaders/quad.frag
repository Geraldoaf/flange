#version 450

const uint FLANGE_QUAD_FLAG_SHADOW    = 1u;
const uint FLANGE_QUAD_FLAG_GRADIENT  = 2u;
const uint FLANGE_QUAD_FLAG_UNDERCURL = 4u;
const uint FLANGE_QUAD_FLAG_ARC       = 8u;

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
} pc;

layout(location = 0) in vec2           v_local_pos;
layout(location = 1) flat in vec2      v_half_size;
layout(location = 2) flat in vec4      v_radii;          /* IQ order: BR, TR, BL, TL */
layout(location = 3) flat in vec4      v_bg_color;
layout(location = 4) flat in vec4      v_border_color;
layout(location = 5) flat in vec4      v_border_widths;  /* top, right, bottom, left */
layout(location = 6) flat in uint      v_clip_id;
layout(location = 7) flat in uint      v_flags;
layout(location = 8) flat in vec2      v_extra;
layout(location = 9) in vec2           v_frag_uv;
layout(location = 10) in vec2          v_logical_pos;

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

/* Aproximacao rapida de erf(x) para sombras Gaussianas analiticas (Evan Wallace) */
vec4 erf_approx(vec4 x) {
    vec4 s = sign(x);
    vec4 a = abs(x);
    x = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    x *= x;
    return s - s / (x * x);
}

float rounded_box_shadow_x(float x, float y, float sigma, float corner, vec2 half_size) {
    float delta = min(half_size.y - corner - abs(y), 0.0);
    float curved = half_size.x - corner + sqrt(max(0.0, corner * corner - delta * delta));
    vec2 integral = 0.5 + 0.5 * erf_approx(vec4((x + curved) / (sigma * 1.41421356),
                                                (x - curved) / (sigma * 1.41421356),
                                                0.0, 0.0)).xy;
    return integral.x - integral.y;
}

float rounded_box_shadow(vec2 p, vec2 half_size, float sigma, float corner) {
    float low = p.y - half_size.y;
    float high = p.y + half_size.y;
    float start = clamp(-3.0 * sigma, low, high);
    float end = clamp(3.0 * sigma, low, high);

    float step_y = (end - start) / 4.0;
    float y = start + step_y * 0.5;
    float value = 0.0;
    for (int i = 0; i < 4; i++) {
        float gaussian = exp(-0.5 * (y * y) / (sigma * sigma)) / (sigma * 2.50662827);
        value += rounded_box_shadow_x(p.x, p.y - y, sigma, corner, half_size) * gaussian * step_y;
        y += step_y;
    }
    return value;
}

float apply_clip(float alpha) {
    if (v_clip_id > 0u && v_clip_id < pc.clip_count) {
        ClipRect c = clips[v_clip_id];
        vec2 half_size = c.rect.zw * 0.5;
        vec2 center = c.rect.xy + half_size;
        vec2 local_p = v_logical_pos - center;
        float max_r = max(min(half_size.x, half_size.y), 0.0);
        /* Reorder (TL, TR, BR, BL) -> IQ (BR, TR, BL, TL) */
        vec4 r = clamp(vec4(c.radii.z, c.radii.y, c.radii.w, c.radii.x), 0.0, max_r);
        float clip_d = sd_rounded_box(local_p, half_size, r);
        float clip_aa = clamp(0.5 - clip_d, 0.0, 1.0);
        alpha *= clip_aa;
    }
    return alpha;
}

void main() {
    vec4 bg = v_bg_color;
    vec4 bd = v_border_color;
    if (pc.is_srgb != 0u) {
        bg.rgb = srgb_to_linear(bg.rgb);
        bd.rgb = srgb_to_linear(bd.rgb);
    }

    if ((v_flags & FLANGE_QUAD_FLAG_SHADOW) != 0u) {
        float sigma = max(v_extra.x, 0.5);
        float spread = v_extra.y;
        vec2 shadow_half = max(v_half_size + vec2(spread), vec2(0.0));
        float max_r = min(shadow_half.x, shadow_half.y);
        float corner = min(max(v_radii.w + spread, 0.0), max_r);
        float shadow = rounded_box_shadow(v_local_pos, shadow_half, sigma, corner);
        float a = apply_clip(bg.a * clamp(shadow, 0.0, 1.0));
        if (a <= 0.0) {
            discard;
        }
        out_color = vec4(bg.rgb * a, a);
        return;
    }

    if ((v_flags & FLANGE_QUAD_FLAG_UNDERCURL) != 0u) {
        float thickness = (v_border_widths.x > 0.0) ? v_border_widths.x : 1.5;
        float period = max(v_extra.x, 2.0);
        float phase = v_extra.y;
        float amp = max(v_half_size.y - thickness * 0.6, 0.5);
        float k = 6.2831853 / period;
        float x_local = v_local_pos.x + v_half_size.x;
        float y_wave = amp * sin(k * x_local + phase);
        float slope = amp * k * cos(k * x_local + phase);
        /* Distancia perpendicular aproximada para espessura uniforme */
        float dist = abs(v_local_pos.y - y_wave) / sqrt(1.0 + slope * slope);
        float aa = clamp(0.5 + thickness * 0.5 - dist, 0.0, 1.0);
        float edge_x = clamp(min(x_local, v_half_size.x * 2.0 - x_local) + 0.5, 0.0, 1.0);
        float a = apply_clip(bg.a * aa * edge_x);
        if (a <= 0.0) {
            discard;
        }
        out_color = vec4(bg.rgb * a, a);
        return;
    }

    if ((v_flags & FLANGE_QUAD_FLAG_ARC) != 0u) {
        float thickness = (v_border_widths.x > 0.0) ? v_border_widths.x : 4.0;
        float outer_r = min(v_half_size.x, v_half_size.y);
        float mid_r = max(outer_r - thickness * 0.5, 0.5);
        float half_t = thickness * 0.5;
        float start_ang = v_extra.x;
        float sweep_ang = clamp(v_extra.y, 0.0, 6.2831853);

        vec2 p = v_local_pos;
        float d_ring = abs(length(p) - mid_r) - half_t;
        float aa = clamp(0.5 - d_ring, 0.0, 1.0);

        if (sweep_ang < 6.2831) {
            float ang = atan(p.y, p.x) - start_ang;
            ang = mod(ang, 6.2831853);
            if (ang > sweep_ang) {
                /* Rounded caps nas pontas do arco */
                vec2 cap0 = vec2(cos(start_ang), sin(start_ang)) * mid_r;
                vec2 cap1 = vec2(cos(start_ang + sweep_ang), sin(start_ang + sweep_ang)) * mid_r;
                float d_cap = min(length(p - cap0), length(p - cap1)) - half_t;
                aa = clamp(0.5 - d_cap, 0.0, 1.0);
            }
        }

        float a = apply_clip(bg.a * aa);
        if (a <= 0.0) {
            discard;
        }
        out_color = vec4(bg.rgb * a, a);
        return;
    }

    float d = sd_rounded_box(v_local_pos, v_half_size, v_radii);
    float outer_aa = clamp(0.5 - d, 0.0, 1.0);
    outer_aa = apply_clip(outer_aa);
    if (outer_aa <= 0.0) {
        discard;
    }

    vec4 color = bg;
    if ((v_flags & FLANGE_QUAD_FLAG_GRADIENT) != 0u) {
        float angle = v_extra.x;
        vec2 dir = vec2(cos(angle), sin(angle));
        float norm = max(abs(dir.x) + abs(dir.y), 1e-6);
        float t = dot(v_frag_uv - vec2(0.5), dir) / norm + 0.5;
        color = mix(bg, bd, clamp(t, 0.0, 1.0));
    } else if (any(greaterThan(v_border_widths, vec4(0.0)))) {
        /* border_widths = (top, right, bottom, left) */
        const float aa = 0.5;
        float top    = (v_border_widths.x == 0.0) ? -aa : v_border_widths.x;
        float right  = (v_border_widths.y == 0.0) ? -aa : v_border_widths.y;
        float bottom = (v_border_widths.z == 0.0) ? -aa : v_border_widths.z;
        float left   = (v_border_widths.w == 0.0) ? -aa : v_border_widths.w;

        vec2 inner_min = -v_half_size + vec2(left, top);
        vec2 inner_max =  v_half_size - vec2(right, bottom);
        vec2 inner_half = max((inner_max - inner_min) * 0.5, vec2(0.0));
        vec2 inner_center = (inner_min + inner_max) * 0.5;

        /* v_radii esta na ordem IQ: (BR, TR, BL, TL) */
        vec4 inner_radii = max(vec4(
            v_radii.x - max(max(right, bottom), 0.0),
            v_radii.y - max(max(right, top), 0.0),
            v_radii.z - max(max(left, bottom), 0.0),
            v_radii.w - max(max(left, top), 0.0)
        ), vec4(0.0));

        float inner_d = sd_rounded_box(v_local_pos - inner_center, inner_half, inner_radii);
        float border_t = clamp(0.5 + inner_d, 0.0, 1.0);
        color = mix(bg, bd, border_t);
    }

    float a = color.a * outer_aa;
    out_color = vec4(color.rgb * a, a);
}
