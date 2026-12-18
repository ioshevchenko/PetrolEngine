cbuffer Constants {
    float4x4 view_proj_matrix;
};

Texture2D    diffuse_texture;
SamplerState diffuse_texture_sampler;

struct VSInput {
    float4 position : ATTRIB0;
    float4 color    : ATTRIB1;
    float2 texcoord : ATTRIB2;
};

struct VSOutput {
    float4 pos   : SV_Position;
    float4 color : TEXCOORD0;
    float2 uv    : TEXCOORD1;
};

[shader("vertex")]
VSOutput vertexMain(VSInput i) {
    VSOutput o;
    o.pos   = mul(i.position, view_proj_matrix);
    o.color = i.color;
    o.uv    = i.texcoord;
    return o;
}

[shader("fragment")]
float4 fragmentMain(VSOutput i) : SV_Target {
    return diffuse_texture.Sample(diffuse_texture_sampler, i.uv) * i.color;
}
