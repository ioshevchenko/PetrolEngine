// Vertex Color Textured Radial (template VertexColorTexturedRadial) — GUI variant.
//
// The HUD "cooldown / progress wheel": a textured quad whose alpha is masked by
// a radial sweep around the quad centre. The sweep amount comes from color.x
// (the GUI element's color.r); the per-pixel angle decides whether the pixel is
// inside the swept arc.
//
// Shares the procedural-quad Constants layout with bitmap.slang so it plugs into
// the same drawBitmap path (no vertex buffer). Faithful port of the original
// transparent technique's pixel math (polynomial atan2 + hard threshold step).

#include "gui_constants.h"

ConstantBuffer<GuiConstants> Constants;

Texture2D    g_Texture;
SamplerState g_Texture_sampler;

struct VSOutput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertexMain(uint id : SV_VertexID) {
    VSOutput o;
    float2 corners[4] = { Constants.pos01.xy, Constants.pos01.zw,
                          Constants.pos23.xy, Constants.pos23.zw };
    float2 pos = corners[id];

    float4 uvRect = Constants.uvRect;
    float2 uvs[4] = {
        float2(uvRect.x, uvRect.y),
        float2(uvRect.z, uvRect.y),
        float2(uvRect.x, uvRect.w),
        float2(uvRect.z, uvRect.w)
    };
    o.uv = uvs[id];

    o.pos = mul(float4(pos, 0.0, 1.0), Constants.transform);
    return o;
}

// Radial sweep mask: 1 inside the arc swept up to `threshold` (0..1), 0 outside,
// with a near-hard edge. Mirrors the original VertexColorTexturedRadial PS math.
float radialMask(float2 uv, float threshold) {
    // Centre the UV: t0 = (v - 0.5, (1 - u) - 0.5)
    float2 t0 = float2(uv.y - 0.5, (1.0 - uv.x) - 0.5);
    float2 a  = abs(t0);

    // Order the magnitudes so the polynomial only ever sees min/max in [0,1].
    float lo   = min(a.x, a.y);
    float hi   = max(a.x, a.y);
    float octant = (a.x - a.y) >= 0.0 ? 0.0 : 1.0;   // |a| >= |b| -> 0 else 1

    float t  = lo / hi;            // ratio in [0,1]
    float t2 = t * t;

    // arctan(t) minimax polynomial (original coefficients).
    float p = t2 * 0.0208351 + (-0.085133);
    p = t2 * p + 0.180141;
    p = t2 * p + (-0.3302995);
    p = t2 * p + 0.999866;
    float atan_t = t * p;

    // Reconstruct the first-quadrant angle, then fold into the full circle.
    float ang = (atan_t * -2.0 + 1.5707964) * octant + atan_t;
    ang += (t0.x >= 0.0) ? 0.0 : -3.1415927;
    float ang2 = ang + ang;

    // Pick the quadrant sign from the centred coords.
    float2 q = ((t0.y - t0.x) >= 0.0) ? t0.xy : t0.yx;
    float qy = (q.y >= 0.0) ? 1.0 : 0.0;
    float qx = (q.x >= 0.0) ? 0.0 : qy;

    float angle = qx * -ang2 + ang;

    // Normalise the angle to [0,1] around the circle and step against the sweep
    // threshold; *360 turns the comparison into a near-hard (1px-AA) edge.
    float radial = (angle + 3.14159) * -0.15786885 + threshold;
    return saturate(radial * 360.0);
}

[shader("fragment")]
float4 fragmentMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float4 tex = g_Texture.Sample(g_Texture_sampler, uv);
    float mask = radialMask(uv, Constants.color.x);

    float4 out_color;
    out_color.xyz = tex.xyz;
    out_color.w   = mask * (tex.w * Constants.color.w);
    return out_color;
}
