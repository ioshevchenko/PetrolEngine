// RmlUi 2D geometry shader.
// Vertices come straight from Rml::Vertex (pixel-space position, RGBA8 premultiplied
// colour, UV). RmlRenderInterface supplies an orthographic projection combined with the
// current RmlUi element transform in the same row-vector convention as the engine's GUI
// shaders (mul(float4(p, 0, 1), transform)).

cbuffer RmlConstants {
    float4x4 transform;
    float2 translation;
    float2 padding;
};

Texture2D rml_texture;
SamplerState rml_texture_sampler;

struct VSInput {
    float2 position : ATTRIB0;
    float4 color    : ATTRIB1;
    float2 uv       : ATTRIB2;
};

struct VSOutput {
    float4 pos   : SV_Position;
    float4 color : TEXCOORD0;
    float2 uv    : TEXCOORD1;
};

[shader("vertex")]
VSOutput vertexMain(VSInput input) {
    VSOutput output;
    float2 translated = input.position + translation;
    output.pos = mul(float4(translated, 0.0, 1.0), transform);
    output.color = input.color;
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VSOutput input) : SV_Target {
    return input.color * rml_texture.Sample(rml_texture_sampler, input.uv);
}
