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

[shader("fragment")]
float4 fragmentMain(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return g_Texture.Sample(g_Texture_sampler, uv) * Constants.color;
}
