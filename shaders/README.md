# Shader System

## Architecture

The core owns the runtime shader infrastructure and a small set of built-in GUI/mesh
pipelines. Module-specific material shaders live outside the core tree in
`modules/<id>/shaders/`.

```
shaders/                      core root (id "core")
  engine/                     core built-ins + neutral material helpers
    frame.slang               canonical PerFrame cbuffer contract
    standard.slang            minimal neutral fallback material
    rect.slang, bitmap.slang, bitmap_radial.slang, blur.slang, text.slang, mesh.slang, rmlui.slang
  shaders.json                declarative core descriptors (engine/standard)
  pipelines.xml               builtin pipelines + shared render-state/sampler presets

modules/<id>/shaders/         module root (id "<id>")
  shaders.json                module shader descriptors
  *.slang, engine/*.slang     module shader sources
```

`ShaderManager` loads descriptors from `shaders.json` in every root. `SlangCompiler`
searches the core root first (so a module cannot shadow `engine/*`), then the owning
module root and other module roots.

## Built-in pipelines (`pipelines.xml`)

- `rect`, `bitmap`, `bitmap_*`, `bitmap_radial`, `blur`, `text`, `text_depth`,
  `vertex_color_textured`, `mesh` are driven by the renderer's GUI/text/mesh paths.
- `render_state_presets` and `sampler_presets` are shared by core pipelines and module
  shader descriptors.

## `shaders.json` contract (version 1)

```json
{
  "version": 1,
  "module": "example",
  "shaders": [
    {
      "name": "example/standard",
      "module": "standard.slang",
      "vertexEntry": "vertexMain",
      "fragmentEntry": "fragmentMain",
      "vertexLayout": "mesh",
      "renderStates": "opaque",
      "defines": [],
      "variants": [
        { "when": ["TRANSLUCENT"], "renderStates": "transparent" },
        { "when": ["NO_CULL"], "renderStates": { "cull_mode": "none" } },
        { "when": ["ALPHA_TEST"], "defines": ["ALPHA_TEST"] }
      ],
      "textures": [
        { "slot": "diffuse_texture", "resource": "g_DiffuseTexture", "sampler": "aniso_wrap", "fallback": "white" },
        { "slot": "bump_normal_texture", "resource": "g_NormalTexture", "sampler": "aniso_wrap", "fallback": "flatNormal" }
      ],
      "materialParams": {
        "cbuffer": "PerMaterial",
        "register": "b2",
        "fields": [
          { "name": "alphaRef", "type": "float", "offset": 0, "default": 0.5 }
        ]
      }
    }
  ]
}
```

Rules:

- Shader names in the core root must use `engine/*`; module shaders must use
  `<moduleId>/*` and must not override `engine/*`. Duplicate names across roots are
  rejected with a diagnostic.
- `renderStates` is either a preset name or an inline object with `depth_enable`,
  `depth_write`, `depth_func`, `cull_mode`, `blend_enable`, `src_blend`, `dst_blend`,
  `color_write`, `depth_bias`, `slope_bias`.
- `variants` apply in declaration order when all listed flags are present on the
  material; `defines` and `renderStates` accumulate/override deterministically.
- Texture `fallback` is one of `white`, `black`, `flatNormal`, `transparent`. The
  default is `white`, except slots/resources containing `normal`, which default to
  `flatNormal`.
- Inline material parameter fields must be 4-byte aligned, non-overlapping, and within
  the declared cbuffer. At PSO creation shader reflection validates the cbuffer name,
  every field name/offset and the buffer size; mismatches fail PSO creation with a
  diagnostic.
- Stage 1 supports `"vertexLayout": "mesh"` (52-byte vertex: position, normal, uv0,
  bone indices, bone weights).

## Material binding

- Texture resources bind by exact `resource` name from the descriptor.
- The sampler variable is derived from the texture resource name:
  `g_DiffuseTexture` -> `g_DiffuseSampler` (also accepted: `<resource>_sampler`,
  `<resource>Sampler`). The `sampler` descriptor field selects a preset from
  `pipelines.xml` (`aniso_wrap`, `linear_wrap`, `linear_clamp`, `point_clamp`).
- If a material provides a texture path that is not loaded yet, the slot fallback is
  bound and the material instance is marked incomplete so rebinding is retried.

## `PerFrame` contract (`engine/frame.slang`)

New shaders import `engine.frame`:

```slang
import engine.frame;
```

It provides:

```slang
cbuffer PerFrame : register(b0) {
    float4x4 g_MVP;
    float4x4 g_World;
    float4x4 g_WorldIT;
    float4   g_CameraPos; // xyz world-space camera position
    float4   g_LightDir;  // xyz primary light direction
    float4   g_Time;      // x scene time in seconds
    float4   g_Params;    // x material intensity, y alpha reference
};
```

`MaterialParams` declared through `materialParams` is bound to the named cbuffer
(register `b2` by default) and populated from the material's named parameters.
Legacy descriptors marked `legacy` keep the 240-byte `MaterialConstants` layout for
backward compatibility with external format resolvers; `legacyKeywordFallback` selects
keyword-based texture binding for them.

## Writing a module shader

1. Create `modules/<id>/shaders/shaders.json` with a descriptor named `<id>/<name>`.
2. Add `<name>.slang` in the same directory (or a subdirectory referenced by `module`).
3. Use `import engine.frame;` for frame constants; declare texture/sampler resources
   with matching names and the sampler naming convention above.
4. Add `materialParams` only when the shader declares the corresponding cbuffer, and
   keep field offsets aligned with the shader declaration.

## Render state presets

| Preset | Depth | Blend | Cull |
|---|---|---|---|
| `opaque` | on, write | off | none |
| `transparent` | on, no write | SrcAlpha/InvSrcAlpha | back |
| `additive` | on, no write | SrcAlpha/One | back |
| `additive_no_cull` | on, no write | One/One | none |
| `gui` | off, no write | SrcAlpha/InvSrcAlpha | none |
| `shadow` | on, write | off, color write off + bias | back |

## Sampler presets

| Preset | Filter | Address |
|---|---|---|
| `aniso_wrap` | anisotropic 8x | wrap |
| `linear_wrap` | linear | wrap |
| `linear_clamp` | linear | clamp |
| `point_clamp` | point | clamp |
