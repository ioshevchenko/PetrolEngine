#include "gui_constants.h"

ConstantBuffer<GuiConstants> Constants;

Texture2D    g_Texture;
SamplerState g_Texture_sampler;
Texture2D    diffuse_texture;
SamplerState diffuse_texture_sampler;

static const float2 kOffsets[12] = {
    float2( 0.5, -1.5), float2( 1.5,  0.5),
    float2(-0.5,  1.5), float2(-1.5, -0.5),
    float2(-3.5,  0.5), float2(-2.5, -1.5),
    float2(-0.5, -3.5), float2( 1.5, -2.5),
    float2( 3.5, -0.5), float2( 2.5,  1.5),
    float2( 0.5,  3.5), float2(-1.5,  2.5)
};

struct VSOutput {
    float4 pos     : SV_Position;
    float2 blurUV  : TEXCOORD0;
    float2 texUV   : TEXCOORD1;
};

[shader("vertex")]
VSOutput vertexMain(uint id : SV_VertexID) {
    VSOutput o;
    float2 corners[4] = { Constants.pos01.xy, Constants.pos01.zw,
                          Constants.pos23.xy, Constants.pos23.zw };
    float2 pos = corners[id];

    float4 uvRect = Constants.uvRect;
    float2 blurUVs[4] = {
        float2(uvRect.x, uvRect.y),
        float2(uvRect.z, uvRect.y),
        float2(uvRect.x, uvRect.w),
        float2(uvRect.z, uvRect.w)
    };
    o.blurUV = blurUVs[id];

    float2 texUVs[4] = {
        float2(0, 0), float2(1, 0),
        float2(0, 1), float2(1, 1)
    };
    o.texUV = texUVs[id];

    pos = pos / Constants.viewport * 2.0 - 1.0;
    pos.y = -pos.y;
    o.pos = float4(pos, 0.0, 1.0);
    return o;
}

[shader("fragment")]
float4 fragmentMain(VSOutput i) : SV_Target {
    float diffuse_r = diffuse_texture.Sample(diffuse_texture_sampler, i.texUV).r;
    float2 step = (diffuse_r / Constants.viewport) * Constants.color.a;

    float3 result = float3(0, 0, 0);
    for (int j = 0; j < 12; j++) {
        result += g_Texture.Sample(g_Texture_sampler, i.blurUV + kOffsets[j] * step).rgb;
    }
    result *= (1.0 / 12.0);

    return float4(result * Constants.color.rgb, saturate(diffuse_r * 50.0) * Constants.color.a);
}
