#version 450

struct FlangeGlyph {
    vec4 bounds; /* x, y, w, h em pixels */
    vec4 uv;     /* u0, v0, u1, v1 no atlas */
    vec4 color;  /* sRGB straight alpha */
};

layout(std430, set = 0, binding = 0) readonly buffer GlyphBuffer {
    FlangeGlyph glyphs[];
};

layout(push_constant) uniform PushConstants {
    vec2 viewport_size;
    uint clip_count;
    uint is_srgb;
    uint clip_id;
    uint _pad;
} pc;

layout(location = 0) out vec2      v_uv;
layout(location = 1) flat out vec4 v_color;
layout(location = 2) out vec2      v_logical_pos;

const vec2 CORNERS[6] = vec2[](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
    vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
);

void main() {
    FlangeGlyph g = glyphs[gl_InstanceIndex];
    if (g.bounds.z <= 0.0 || g.bounds.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    vec2 c = CORNERS[gl_VertexIndex];
    vec2 pos_px = g.bounds.xy + c * g.bounds.zw;
    vec2 ndc = (pos_px / pc.viewport_size) * 2.0 - 1.0;

    gl_Position = vec4(ndc, 0.0, 1.0);
    v_uv = mix(g.uv.xy, g.uv.zw, c);
    v_color = g.color;
    v_logical_pos = pos_px;
}
