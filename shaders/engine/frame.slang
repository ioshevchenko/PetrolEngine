// Canonical neutral per-frame contract for module and engine material shaders.
//
// Import with:
//     import engine.frame;
//
// C++ side layout: render::FrameConstants (DiligentRenderer.cpp).
// All values are row-vector friendly matrices, matching the rest of the engine.
//
// Keep this layout stable: Stage 1 shaders (engine/standard and future
// modules/<id>/shaders/*.slang) rely on these exact offsets. Legacy Diesel
// category shaders declare their own PerFrame buffers and are intentionally
// left unchanged.

module frame;

public cbuffer PerFrame : register(b0) {
    public float4x4 g_MVP;
    public float4x4 g_World;
    public float4x4 g_WorldIT;
    public float4   g_CameraPos;   // xyz = world-space camera position; w unused
    public float4   g_LightDir;    // xyz = primary light direction; w unused
    public float4   g_Time;        // x = scene time in seconds; yzw reserved
    public float4   g_Params;      // x = material intensity, y = alpha reference; zw reserved
};
