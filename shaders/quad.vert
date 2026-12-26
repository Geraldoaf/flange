#version 450

/* Flags de FlangeQuad.flags (espelhados em src/vk/vk_internal.h / flange.h) */
const uint FLANGE_QUAD_FLAG_SHADOW    = 1u; /* 1 << 0: box-shadow analitica via erf */
const uint FLANGE_QUAD_FLAG_GRADIENT  = 2u; /* 1 << 1: gradiente linear bg -> border_color */
const uint FLANGE_QUAD_FLAG_UNDERCURL = 4u; /* 1 << 2: sublinhado ondulado senoidal */
const uint FLANGE_QUAD_FLAG_ARC       = 8u; /* 1 << 3: arco/anel SDF (spinner/progresso) */

struct FlangeQuad {
    vec4 bounds;        /* x, y, w, h em pixels */
    vec4 corner_radii;  /* TL, TR, BR, BL */
    vec4 border_widths; /* top, right, bottom, left */
    vec4 bg_color;      /* sRGB straight alpha */
    vec4 border_color;  /* sRGB straight alpha (ou cor final do gradiente) */
    uint clip_id;       /* 0 = sem clip; >=1 indexa clip_rects[clip_id] */
    uint flags;
    uint _pad0;         /* shadow: float sigma; gradient: float angle_rad */
    uint _pad1;         /* shadow: float spread */
};

layout(std430, set = 0, binding = 0) readonly buffer QuadBuffer {
    FlangeQuad quads[];
};

layout(push_constant) uniform PushConstants {
    vec2 viewport_size; /* largura e altura em pixels fisicos */
    uint clip_count;
    uint is_srgb;
} pc;

layout(location = 0) out vec2           v_local_pos;
layout(location = 1) flat out vec2      v_half_size;
layout(location = 2) flat out vec4      v_radii;
layout(location = 3) flat out vec4      v_bg_color;
layout(location = 4) flat out vec4      v_border_color;
layout(location = 5) flat out vec4      v_border_widths; /* top, right, bottom, left */
layout(location = 6) flat out uint      v_clip_id;
layout(location = 7) flat out uint      v_flags;
layout(location = 8) flat out vec2      v_extra;         /* shadow: (sigma, spread); grad: (angle, 0) */
layout(location = 9) out vec2           v_frag_uv;
layout(location = 10) out vec2          v_logical_pos;

/* 2 triangulos formando 1 quad (6 vertices sem vertex buffer) */
const vec2 CORNERS[6] = vec2[](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
    vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
);

void main() {
    FlangeQuad q = quads[gl_InstanceIndex];

    if (q.bounds.z <= 0.0 || q.bounds.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    vec2 c = CORNERS[gl_VertexIndex];
    vec2 size = q.bounds.zw;
    vec2 half_size = size * 0.5;

    float expand = 0.0;
    vec2 extra = vec2(0.0);
    if ((q.flags & FLANGE_QUAD_FLAG_SHADOW) != 0u) {
        float sigma = (q._pad0 != 0u) ? max(uintBitsToFloat(q._pad0), 0.5) : 8.0;
        float spread = (q._pad1 != 0u) ? uintBitsToFloat(q._pad1) : 0.0;
        expand = sigma * 3.0 + max(spread, 0.0);
        extra = vec2(sigma, spread);
    } else if ((q.flags & FLANGE_QUAD_FLAG_GRADIENT) != 0u) {
        float angle = (q._pad0 != 0u) ? uintBitsToFloat(q._pad0) : 0.0;
        extra = vec2(angle, 0.0);
    } else if ((q.flags & FLANGE_QUAD_FLAG_UNDERCURL) != 0u) {
        float period = (q._pad0 != 0u) ? max(uintBitsToFloat(q._pad0), 2.0) : 8.0;
        float phase  = (q._pad1 != 0u) ? uintBitsToFloat(q._pad1) : 0.0;
        extra = vec2(period, phase);
    } else if ((q.flags & FLANGE_QUAD_FLAG_ARC) != 0u) {
        float start_ang = (q._pad0 != 0u) ? uintBitsToFloat(q._pad0) : 0.0;
        float sweep_ang = (q._pad1 != 0u) ? uintBitsToFloat(q._pad1) : 4.71238898; /* 1.5*PI */
        extra = vec2(start_ang, sweep_ang);
    }

    vec2 min_pos = q.bounds.xy - vec2(expand);
    vec2 draw_size = size + vec2(expand * 2.0);
    vec2 pos_px = min_pos + c * draw_size;

    /* Pixels -> NDC Vulkan */
    vec2 ndc = (pos_px / pc.viewport_size) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);

    vec2 center = q.bounds.xy + half_size;
    v_local_pos = pos_px - center; /* centrado na origem do box original, em pixels */
    v_logical_pos = pos_px;
    v_half_size = half_size;
    v_frag_uv = c;

    /* Swizzle CSS [TL, TR, BR, BL] -> Inigo Quilez Y-down [BR, TR, BL, TL] + clamp */
    float max_r = min(half_size.x, half_size.y);
    v_radii = min(q.corner_radii.zywx, vec4(max_r));

    v_bg_color = q.bg_color;
    v_border_color = q.border_color;
    v_border_widths = max(q.border_widths, vec4(0.0));
    v_clip_id = q.clip_id;
    v_flags = q.flags;
    v_extra = extra;
}
