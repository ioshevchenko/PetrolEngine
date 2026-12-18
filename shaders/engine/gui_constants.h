#ifndef PETROLENGINE_GUI_CONSTANTS_H
#define PETROLENGINE_GUI_CONSTANTS_H

// Single source of truth for the GUI "Constants" buffer layout, shared by the
// procedural-quad pipelines (rect/bitmap/bitmap_radial/blur) and the C++ renderer
// that fills it. Included by both .slang (Slang preprocessor) and C++ — keeping the
// CPU struct and the GPU cbuffer from drifting apart.

#ifdef __cplusplus
    #include "BasicMath.hpp"
    #define GC_FLOAT4   Diligent::float4
    #define GC_FLOAT2   Diligent::float2
    #define GC_FLOAT4X4 Diligent::float4x4
    namespace render {
#else
    #define GC_FLOAT4   float4
    #define GC_FLOAT2   float2
    #define GC_FLOAT4X4 float4x4
#endif

struct GuiConstants {
    GC_FLOAT4   pos01;     // corner TL.xy, TR.xy   (pixel/local space)
    GC_FLOAT4   pos23;     // corner BL.xy, BR.xy
    GC_FLOAT4   uvRect;    // (u0, v0, u1, v1)
    GC_FLOAT4   color;     // tint; .x doubles as the radial sweep threshold
    // Local→clip transform, applied as mul(corner, transform) — exactly the engine's
    // gui shader (column_major view_proj_matrix : c0). Screen workspaces feed the
    // pixel→NDC ortho; world-linked workspaces feed pixelToWorld × camera viewProj,
    // so the same quad path draws 2D or in 3D with no viewport divide.
    GC_FLOAT4X4 transform;
    GC_FLOAT2   viewport;  // (width, height) in pixels — used by blur/radial sizing
};

#ifdef __cplusplus
    }  // namespace render
#endif

#undef GC_FLOAT4
#undef GC_FLOAT2
#undef GC_FLOAT4X4

#endif
