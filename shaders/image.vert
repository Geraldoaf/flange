#version 450

layout(push_constant) uniform PushConstants {
    vec2 viewport_size;
    uint clip_count;
    uint is_srgb;
    uint clip_id;
    uint _pad0;
    uint _pad1;
    uint _pad2;
    vec4 bounds;       /* x, y, w, h em pixels */
    vec4 uv;           /* u0, v0, u1, v1 */
    vec4 corner_radii; /* TL, TR, BR, BL */
    vec4 tint;         /* sRGB straight alpha */
} pc;

layout(location = 0) out vec2      v_uv;
layout(location = 1) out vec2      v_local_pos;
layout(location = 2) flat out vec2 v_half_size;
layout(location = 3) flat out vec4 v_radii;
layout(location = 4) out vec2      v_logical_pos;

const vec2 CORNERS[6] = vec2[](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
    vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
);

void main() {
    if (pc.bounds.z <= 0.0 || pc.bounds.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }

    vec2 c = CORNERS[gl_VertexIndex];
    vec2 size = pc.bounds.zw;
    vec2 pos_px = pc.bounds.xy + c * size;

    vec2 ndc = (pos_px / pc.viewport_size) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);

    vec2 half_size = size * 0.5;
    v_uv = mix(pc.uv.xy, pc.uv.zw, c);
    v_local_pos = (c - 0.5) * size;
    v_logical_pos = pos_px;
    v_half_size = half_size;

    float max_r = min(half_size.x, half_size.y);
    v_radii = min(pc.corner_radii.zywx, vec4(max_r));
}
