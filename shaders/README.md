# Shader System

## Architecture

```
render_template_database (XML)
  └─ template "generic_opaque_base"
       ├─ category: "generic"
       ├─ featureFlags: ["DIFFUSE_TEXTURE", "NORMALMAP"]
       ├─ technique "default"
       │    └─ method → shader module + entry points + render states
       └─ technique "shadow_caster"
            └─ method → depth-only shader

ShaderManager resolves template → .slang module → compiled PSO
```

Two concepts:
- **Render template** — describes WHAT a material needs (textures, flags, render states)
- **Shader module** (.slang) — the actual GPU code, parametric via Slang interfaces

## Directory layout

```
shaders/
├── engine/              # Framework modules (interfaces, structs, builtins)
│   ├── material.slang   # IMaterial interface + SurfaceData
│   ├── materials.slang  # Concrete materials (DiffuseMaterial, PBRMaterial, ...)
│   ├── vertex.slang     # IVertexTransform interface + StandardTransform, etc.
│   ├── lighting.slang   # ILighting interface + SimpleLighting, SpecularLighting
│   ├── rect.slang       # Builtin: fillRect
│   ├── bitmap.slang     # Builtin: drawBitmap / drawText
│   ├── blur.slang       # Builtin: drawBlur
│   └── mesh.slang       # Builtin: drawMesh (debug)
├── generic.slang        # 3D geometry (world objects, characters, props)
├── gui.slang            # 2D UI elements
├── effect.slang         # Particles / effects
├── decal.slang          # Decals
├── opacity.slang        # Transparent geometry
├── landscape.slang      # Terrain
└── generic_customizable.slang  # Per-instance tint/customization
```

## How to write a material shader

### 1. Category shader (the entry point file)

Each category (`generic`, `gui`, `effect`, etc.) has one .slang file with `vertexMain` and `fragmentMain`. It defines:
- What vertex attributes it expects (VSInput)
- What cbuffer uniforms it needs (PerFrame)
- How it uses the material interface

Example — minimal category shader:

```slang
import engine.material;

type_param TMaterial : IMaterial;
extern TMaterial gMaterial;

cbuffer PerFrame : register(b0) {
    float4x4 g_MVP;
};

struct VSInput {
    float3 position : ATTRIB0;
    float2 uv0      : ATTRIB1;
};

struct VSOutput {
    float4 pos : SV_Position;
    float2 uv0 : TEXCOORD0;
};

[shader("vertex")]
VSOutput vertexMain(VSInput inp) {
    VSOutput o;
    o.pos = mul(float4(inp.position, 1.0), g_MVP);
    o.uv0 = inp.uv0;
    return o;
}

[shader("fragment")]
float4 fragmentMain(VSOutput inp) : SV_Target {
    SurfaceData surface = gMaterial.evaluate(inp.uv0);
    return float4(surface.albedo, surface.alpha);
}
```

Key rules:
- Always `import engine.material` for `IMaterial` / `SurfaceData`
- Use `type_param TMaterial : IMaterial` — ShaderManager specializes this at compile time
- Entry points are `vertexMain` and `fragmentMain` with `[shader("vertex")]` / `[shader("fragment")]`
- Vertex attributes use `ATTRIB0`, `ATTRIB1`, ... (Diligent convention)

### 2. Material implementation (in engine/materials.slang)

Add a new struct implementing `IMaterial`:

```slang
public struct MyCustomMaterial : IMaterial {
    public Texture2D    myTexture;
    public SamplerState mySampler;
    public float3       myParam;

    public SurfaceData evaluate(float2 uv) {
        SurfaceData s = defaultSurface();
        float4 tex = myTexture.Sample(mySampler, uv);
        s.albedo = tex.rgb * myParam;
        s.alpha = tex.a;
        return s;
    }
};
```

Rules:
- Implements `IMaterial` → must have `SurfaceData evaluate(float2 uv)`
- Textures + samplers are declared as struct fields (Slang binds them automatically)
- Call `defaultSurface()` as starting point — it sets safe defaults for all fields
- Optional: also implement `ITintable`, `IEmissive`, `IOpacityController`

### 3. How ShaderManager connects them

Given a render template with:
- `category = "generic"`
- `featureFlags = ["DIFFUSE_TEXTURE", "NORMALMAP"]`

ShaderManager does:
1. Picks module `generic.slang` (from category)
2. Resolves `TMaterial` → `DiffuseNormalMaterial` (from feature flags)
3. Resolves `TLighting` → `SpecularLighting` (if generic has lighting param)
4. Resolves `TTransform` → `StandardTransform` (default)
5. Compiles via Slang with these specializations → HLSL/DXBC/SPIR-V

### 4. Feature flag → material type mapping

| Feature flags                          | Material type              |
|----------------------------------------|----------------------------|
| (none)                                 | FlatMaterial               |
| DIFFUSE_TEXTURE                        | DiffuseMaterial            |
| DIFFUSE_TEXTURE + NORMALMAP            | DiffuseNormalMaterial      |
| DIFFUSE_TEXTURE + NORMALMAP + OPACITY  | DiffuseNormalOpacityMaterial |
| DIFFUSE_TEXTURE + NORMALMAP + GSMA     | PBRMaterial                |
| DIFFUSE_TEXTURE + TINT                 | TintedDiffuseMaterial      |
| DIFFUSE_TEXTURE + EMISSIVE             | EmissiveMaterial           |

### 5. Adding a new vertex transform

In `engine/vertex.slang`:

```slang
public struct MyTransform : IVertexTransform {
    public float myParam;

    public float4 transformPosition(float3 localPos, FrameData frame) {
        float3 modified = localPos;
        modified.y += myParam;
        return mul(float4(modified, 1.0), frame.mvp);
    }
};
```

### 6. Adding a new lighting model

In `engine/lighting.slang`:

```slang
public struct MyLighting : ILighting {
    public float3 shade(SurfaceData surface, LightContext ctx) {
        // your lighting math
        return surface.albedo;
    }
};
```

## Technique: default

The `default` technique is the standard rendering path. It uses the full material pipeline:
- Vertex transform → world space
- Material evaluation → surface data
- Lighting → final color

This is the only technique we implement now. All templates must have `<technique name="default">`.

## Render states and sampler states

All render states and sampler states are defined in `pipelines.xml`, NOT in shader code or C++.

### pipelines.xml structure

```xml
<shader_system>
    <!-- Named sampler presets -->
    <sampler_presets>
        <sampler name="aniso_wrap" min_filter="anisotropic" mag_filter="anisotropic"
                 mip_filter="linear" address_u="wrap" address_v="wrap" max_anisotropy="8"/>
    </sampler_presets>

    <!-- Named render state presets -->
    <render_state_presets>
        <states name="opaque" depth_enable="true" depth_write="true"
                depth_func="less_equal" cull_mode="back"/>
        <states name="transparent" depth_enable="true" depth_write="false"
                blend_enable="true" src_blend="src_alpha" dst_blend="inv_src_alpha"/>
    </render_state_presets>

    <!-- Builtin pipelines (rect, bitmap, blur, mesh) -->
    <pipelines>
        <pipeline name="bitmap" module="engine/bitmap" render_states="gui">
            <sampler resource="g_Texture" preset="linear_clamp"/>
            <variable resource="g_Texture" type="dynamic"/>
        </pipeline>
    </pipelines>

    <!-- Material categories (maps XML template name → shader) -->
    <categories>
        <category name="generic" module="generic">
            <technique name="default" render_states="opaque"/>
            <technique name="shadow_caster" render_states="shadow"/>
            <sampler variable="diffuse_texture" preset="aniso_wrap"/>
            <flag_override flag="TRANSPARENT" render_states="transparent"/>
            <flag_override flag="DOUBLE_SIDED" cull_mode="none"/>
        </category>
    </categories>
</shader_system>
```

### Render state presets (from original engine analysis)

| Preset | Depth | Blend | Cull | Use case |
|--------|-------|-------|------|----------|
| `opaque` | on, write | off | back | generic, landscape |
| `transparent` | on, no write | SrcAlpha/InvSrcAlpha | back | opacity, decal |
| `additive` | on, no write | One/One | back | effects |
| `gui` | off | SrcAlpha/InvSrcAlpha | none | UI |
| `gui_opaque` | off | off | none | fillRect |
| `shadow` | on, write | off, no color | back + bias | shadow_caster |

### Sampler presets (from original engine analysis)

| Preset | Filter | Address | Use case |
|--------|--------|---------|----------|
| `aniso_wrap` | Anisotropic | Wrap | diffuse/normal maps (most common) |
| `linear_clamp` | Linear | Clamp | UI textures, post-process |
| `linear_wrap` | Linear | Wrap | tiling textures |
| `point_clamp` | Point | Clamp | lookup tables |

### XML template → shader mapping

Template name from `render_template_database` follows the pattern:
```
category:FLAG1:FLAG2:...
```

The `category` field selects the `.slang` module via `<category module="...">`.
Feature flags select Slang type specializations (material type, lighting, transform).
Technique name selects render states from `<technique render_states="...">`.
Flag overrides can change render states per-flag (e.g., TRANSPARENT → transparent blend).

## Builtin shaders (engine/*)

`rect.slang`, `bitmap.slang`, `blur.slang`, `mesh.slang` are standalone — they don't use the interface system. They're compiled directly by `DiligentRenderer::compileSlang()` for built-in drawing operations (UI rects, text, textures, debug meshes).

Builtin shaders are simpler:
- No `type_param` / `extern`
- Own cbuffer + vertex layout
- Direct computation in fragment shader

## Stage 1: modular shaders (`modules/<id>/shaders/`)

Module shaders live in `modules/<id>/shaders/` next to the module manifest. The engine
loads `shaders.json` from the core root and from every initialized module directory
(sorted by module id) and compiles `.slang` files from the owning root with the core root
on the Slang search path.

- Shader names use `<moduleId>/*`; the `engine/*` prefix is reserved for the core.
- A duplicate shader name across roots is rejected with a diagnostic.
- `shaders.json` version 1 fields: `name`, `module`, `vertexEntry`, `fragmentEntry`,
  `vertexLayout` (Stage 1 supports `"mesh"`), `renderStates` (preset name or inline
  object with `depth_enable`, `depth_write`, `depth_func`, `cull_mode`, `blend_enable`,
  `src_blend`, `dst_blend`, `color_write`, `depth_bias`, `slope_bias`), `defines`,
  `variants` (`when` flags -> `defines` / `renderStates`), `textures` (`slot`, `resource`,
  `sampler` preset, `fallback` = `white` | `black` | `flatNormal` | `transparent`), and
  `materialParams` (`cbuffer`, `register`, `fields` with `name`, `type`, `offset`,
  `default`).
- Explicit material shader names resolve through `shaders.json`, then module name
  resolvers, then the core fallback `engine/standard` (with a one-time diagnostic).
  Legacy Diesel `templateHash` materials continue through the temporary
  `RenderTemplateTable` adapter and keep their old `PerFrame`/`MaterialConstants` layout.
- New shaders import `engine.frame` for the canonical `PerFrame` cbuffer
  (`g_MVP`, `g_World`, `g_WorldIT`, `g_CameraPos`, `g_LightDir`, `g_Time`, `g_Params`).
  The renderer fills real camera position and scene time for Stage 1 shaders.
- Optional `PerMaterial` cbuffer parameters are validated through Diligent/Slang
  reflection at PSO creation; declared field names/offsets must match.
- Texture resources bind by exact `TextureSlotDesc::resource`; sampler variables follow
  the `g_DiffuseTexture` -> `g_DiffuseSampler` naming convention (or
  `<resource>_sampler` / `<resource>Sampler`).

## Slang specifics

- Modules use `import engine.material` syntax (dots = directory separators)
- `[shader("vertex")]` / `[shader("fragment")]` attributes mark entry points
- `type_param T : Interface` declares a generic type parameter
- `extern T gInstance` declares an external instance that Slang specializes
- `public` is required on structs/methods that cross module boundaries
- `Texture2D` and `SamplerState` in struct fields become shader resources
