#include "gui_constants.h"

ConstantBuffer<GuiConstants> Constants;

struct VSOutput {
    float4 pos : SV_Position;
};

[shader("vertex")]
VSOutput vertexMain(uint id : SV_VertexID) {
    VSOutput o;
    float2 corners[4] = { Constants.pos01.xy, Constants.pos01.zw,
                          Constants.pos23.xy, Constants.pos23.zw };
    float2 pos = corners[id];

    o.pos = mul(float4(pos, 0.0, 1.0), Constants.transform);
    return o;
}

[shader("fragment")]
float4 fragmentMain() : SV_Target {
    return Constants.color;
}
