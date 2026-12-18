// Minimal neutral fallback material for the engine/core and shader tests.
// Uses the Stage-1 "mesh" vertex layout (52-byte interleaved vertex).

import engine.frame;

Texture2D    g_DiffuseTexture;
SamplerState g_DiffuseSampler;

struct VSInput {
    float3 position    : ATTRIB0;
    float3 normal      : ATTRIB1;
    float2 uv0         : ATTRIB2;
    uint4  boneIndices : ATTRIB3;
    float4 boneWeights : ATTRIB4;
};

struct VSOutput {
    float4 pos       : SV_Position;
    float3 worldNorm : TEXCOORD0;
    float2 uv0       : TEXCOORD1;
};

[shader("vertex")]
VSOutput vertexMain(VSInput inp) {
    VSOutput o;
    o.pos = mul(float4(inp.position, 1.0), g_MVP);
    o.worldNorm = normalize(mul(float4(inp.normal, 0.0), g_WorldIT).xyz);
    o.uv0 = inp.uv0;
    return o;
}

[shader("fragment")]
float4 fragmentMain(VSOutput inp) : SV_Target {
    float4 tex = g_DiffuseTexture.Sample(g_DiffuseSampler, inp.uv0);
    float ndl = saturate(dot(normalize(inp.worldNorm), -normalize(g_LightDir.xyz)));
    float lighting = ndl * 0.7 + 0.3;
    float intensity = g_Params.x;
    return float4(tex.rgb * lighting * intensity, tex.a);
}
