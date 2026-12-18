cbuffer MeshCB {
    float4x4 MVP;
};

struct VSInput {
    float3 pos    : ATTRIB0;
    float3 normal : ATTRIB1;
};

struct VSOutput {
    float4 pos    : SV_Position;
    float3 normal : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertexMain(VSInput inp) {
    VSOutput o;
    o.pos = mul(float4(inp.pos, 1.0), MVP);
    o.normal = inp.normal;
    return o;
}

[shader("fragment")]
float4 fragmentMain(float4 pos : SV_Position, float3 normal : TEXCOORD0) : SV_Target {
    float3 lightDir = normalize(float3(0.3, -0.6, 0.7));
    float3 n = normalize(normal);
    float ndl = abs(dot(n, lightDir));
    float diff = ndl * 0.6 + 0.4;
    return float4(diff * 0.45, diff * 0.5, diff * 0.6, 1.0);
}
