# Mount-aware resource resolution

PetrolEngine addresses mounted resources with a single URI form:

```
mount://<mount_id>/<resource_path>
```

Examples:

```
mount://hl2/maps/d1_trainstation_01
mount://cstrike/maps/de_dust2
mount://portal/materials/metal/wall
mount://hl2/models/props_c17/oildrum001
mount://pd2/units/...
```

The implementation is neutral core code (`core/Package/ResourceUri.hpp`,
`ResourceIdentity.hpp`, `MountManager.hpp`, `ResourceResolver.hpp`). The core
does not know about Source, Diesel, PAYDAY 2, HL2 or Portal.

## URI syntax and normalization

`core::package::parseResourceUri` parses `mount://<id>/<path>` and returns a
controlled error instead of throwing:

- `mount://` with an empty mount id or empty path is invalid.
- Backslashes are accepted as path separators and converted to `/`.
- Repeated separators are collapsed and `.` segments are removed.
- Any `..` segment is rejected (`ResourceUriError::Traversal`). A mount URI can
  never address outside its mount root; resolution always uses package source
  lookup, never direct filesystem path concatenation from URI text.
- NUL/control characters in the mount id and embedded NULs are rejected.
- Paths are **not** globally lowercased. A source keeps its own case
  sensitivity (for example the Source mount stores lowercase paths, while
  Diesel idstring hashes remain byte-for-byte legacy hashes). Legacy paths
  without `mount://` are also left untouched.

`ResourceUri::toString()` returns `mount://<id>/<path>`; a relative/legacy
request keeps its path string.

## Resolution modes

### Explicit URI

When a request starts with `mount://`, `MountManager::resolve` resolves only
from the named mount:

- unknown mount id -> `MountNotFound`;
- disabled mount -> `MountDisabled`;
- invalid URI/traversal -> `InvalidUri`;
- missing resource in that mount -> `NotFound`.

An explicit request **never** falls back to another mount, even if another
active mount contains the same local path. A source that claims the resource
(`has == true`) but fails to read/load is reported as `ReadError` and also does
not fall back.

### Implicit dependency with parent context

`ResourceResolveContext` is an explicit value passed through the loading chain
(scene -> model -> material -> texture). It holds the identity of the parent
resource, including the mount that actually supplied it:

1. The parent mount is searched first, provided it is still enabled.
2. If the resource is absent there, the regular active mount order is searched
   (priority descending; at equal priority the most recently mounted manual
   mount wins).
3. The already tried parent source is skipped to avoid duplicate probes.
4. Overlays and existing priorities keep their meaning.
5. After a successful fallback, the found resource's identity becomes the new
   parent context, so further dependencies inherit the actual source.

Example:

```
mount://portal/maps/test
  -> materials/wall         (absent in portal)
      -> resolves in mount://hl2/materials/wall
          -> textures/wall_d is searched in hl2 first
```

An explicit `mount://...` URI inside a dependency always overrides the implicit
parent context.

### Legacy paths

Requests without `mount://` and without a parent context follow the existing
active source priority order exactly as before. This preserves:

- directory overlays and their priority;
- Diesel idstring path/extension hashing and Lua bindings;
- original PAYDAY 2 bundle/crate reads and numeric-hash calls;
- existing C# mount loading modes.

Legacy path strings are not normalized by the new URI layer.

## Resource identity and canonical keys

`core::package::ResourceIdentity` keeps the source and local resource identity
separate:

- `mountId` - actual source mount;
- `generation` - monotonic source generation (a new value on remount or
  re-enable);
- `path` - normalized local path when available;
- `pathHash` / `extHash` - original local path hash and type/extension hash;
- `variant` - optional variant discriminator.

The original Diesel `pathHash` is never replaced by a hash of the full URI
string. A material, texture and model with the same local path remain distinct
because `extHash` is part of the identity. `ResourceIdentity::cacheKey()`
returns a compact length-delimited string usable as a CPU/GPU cache key.

Fallback canonicalization:

```
portal -> materials/brick/wall -> hl2
canonical identity: mount://hl2/materials/brick/wall
```

A direct request for `mount://hl2/materials/brick/wall` produces the same
identity/cache key as the fallback request, so the same GPU texture is reused.

## Dependency context across C++ and C#

Context is never stored in a global `currentMount` variable and is not based on
`thread_local`. Parallel, nested and deferred requests keep independent values.

- `SceneAsset`, `SceneAssetMaterial` and resolved provider results carry a
  `ResourceIdentity` for their actual source.
- `render::model::resolveModelAssetWithSource`, `core::resolveMaterialAssetWithSource`
  and `render::resolveTextureAssetWithSource` return both the asset and source
  identity. The legacy provider callbacks remain registered/compatible;
  context-aware overloads are additive.
- `CSharpResourceBridge` observes `MountManager` lifecycle events and orders its
  sources by the same priority/sequence rules. Its providers accept
  `ResourceResolveContext`, honor explicit URIs, and return the actual source
  identity. A mount entry whose loader fails claims the resource and stops
  fallback.
- `Scene::applySceneAssetEntity` resolves model, then material, then texture
  slots using the identity inherited at each step. `MeshInstance::AtomMaterial`
  keeps the original texture path strings for compatibility and additionally
  stores resolved texture identities plus the dependency context.
- `CSharpHost`'s `Scene.Spawn` native entry uses the string path overload so
  `mount://` URIs are not hashed as legacy Idstrings. `Scene::load` already
  receives the URI string.

The Source mount registers per-file resource loaders for its own content.
Sibling HL2 content is owned by the `hl2` mount so Portal/CS:S fallback resolves
to `mount://hl2/...` with canonical identity. Embedded BSP pakfiles are applied
with `SourceFileSystem.SetMapPakFile`, replacing the previous map's override so
two maps of one mount do not leak same-named embedded materials into each
other. The existing loose > embedded pak > VPK order is unchanged.

Map-local `VMT` parsing and inline material overrides are isolated per BSP load.
Map-local VTF decoding through a shared mount filesystem is still bounded by
the single active map-pak scope of that mount (see limitations).

## CPU/GPU cache rules

- Decoded/provider resources inside `CSharpPackageSource` are cached per source
  snapshot; held copies remain valid after unmount.
- `DiligentRenderer` keys GPU textures and `m_attemptedTextures` /
  provider-generation entries by `ResourceIdentity::cacheKey()` when an
  identity is known. Legacy path-only callers (GUI/Lua) retain a path alias
  pointing at the same GPU view; no duplicate texture upload is created.
- Provider-backed GPU textures still track the provider generation epoch, so a
  provider replacement drops stale views even for the same source generation.
- `m_materialInstanceCache` keys include the resolved texture identity key per
  slot instead of only the path string. Same-named textures from different
  mounts or generations therefore cannot share a wrong SRB/binding. The key
  continues to include shader/PSO key, skinned flag, `intensity`, `alphaRef`,
  texture slots, material parameters and flags.
- PSO keys (`materialPSOKey`) contain only shader + flags (or legacy template
  hash); no mount id is added there, so compatible pipeline state objects are
  still shared across mounts.
- Direct and fallback requests that resolve to the same source/generation/
  path/extension hash produce the same texture key and one GPU upload.

## Mount lifecycle

- `mount` assigns a globally unique generation and notifies registered
  `IMountStateListener` sources outside the manager lock.
- `disable`/`unmount` remove the source from active resolution immediately.
  New requests cannot receive its resources from a stale cache.
- `Enable` after disable or `Remount` with the same id creates/assigns a fresh
  generation, so old identity keys are never reused for different content.
- `setPriority` re-sorts active mounts; `GameMountRegistry::enableMount` on an
  already enabled mount forwards a priority change.
- Already returned `AssetData`/BUILT resources and in-flight source snapshots
  keep their ownership until consumers release them (shared ownership of source
  snapshots and GPU views).
- `MountManager` copies the mount list and releases its mutex before invoking
  loaders/decoders/GPU work. External listener callbacks run after unlocking.

`IMountStateListener` registration uses a small explicit side table
(`registerMountStateListener` / `unregisterMountStateListener`) instead of
cross-module RTTI, because some renderer targets are built with `/GR-`.

## C++ examples

```cpp
using namespace core::package;

MountManager* mounts = packages.mountManager();

// Explicit URI (never falls back).
auto wall = mounts->resolve("mount://cstrike/materials/brick/wall", "material");

// Implicit dependency using parent context.
auto ctx = ResourceResolveContext::from(sceneAsset.resolvedSource);
auto resolved = mounts->resolve("materials/brick/wall_d", "texture", ctx);
if (resolved.found())
    auto key = resolved.identity.cacheKey();

// Read with the same selection; a claimed read failure is not masked by fallback.
ResolvedResource resolution;
auto bytes = mounts->readResolved("mount://hl2/maps/d1_trainstation_01",
                                  "scene", {}, &resolution);
```

C# mount API:

```csharp
Mounts.Enable("hl2");
Mounts.Enable("cstrike");
Mounts.Enable("portal");

Scene.Load("mount://cstrike/maps/de_dust2");
Scene.Spawn("mount://hl2/models/props_c17/oildrum001", position);

// Compact explicit resolve to the actual source.
var source = Mounts.Resolve("mount://cstrike/materials/brick/wall", "material");
if (source is { } s)
{
    // s.MountId == "cstrike"
    // s.CanonicalUri == "mount://cstrike/materials/brick/wall"
}
```

C# mount authors keep registering relative resource paths with
`MountContext.RegisterResourceLoader` / `AddAsset`; they do not need to add
`mount://` to internal dependencies. The engine supplies the parent context and
records the actual source in `SceneAsset.resolvedSource` /
`SceneAssetMaterial.resolvedSource` and renderer material texture identities.

## RmlUi compatibility

Existing RmlUi `mount://<path>` lookups (for example `mount://ui/panel.rml`)
remain valid when the first segment is not a known mount id: they retain the
old "force package lookup" behavior with lowercase forward-slash path
normalization. When the first segment does match a mounted source, the new
explicit semantics apply (`mount://<mount_id>/<path>`), select only that mount
and never fall back. Invalid URIs and traversal segments return a missing file
handle. Plain relative paths still check the local filesystem first and then
fall back to package lookup.

## Error behavior

- Explicit URI missing/unknown/disabled/invalid: controlled resolution status
  (`NotFound`, `MountNotFound`, `MountDisabled`, `InvalidUri`), no fallback.
- Found resource whose source/loader/decoder fails: `ReadError` or null result
  from the provider, no substitution of another mount's same-named resource.
- Missing resource (no source claims it): normal miss; empty return/`nullopt`.
- Legacy `MountManager::read(hash, ext)` behavior is unchanged.

## Limitations / next stages

- Map-local pak resources are isolated per BSP load for parsed inline material
  data; a map-local VTF that is only inside a BSP pakfile and requested later
  through the shared mount filesystem currently shares the mount's latest
  map-pak scope rather than a per-map scene scope.
- SceneInstance/LocalId/components/events/source entity conversion/BSP
  collision/Physics API remain out of scope for Stage 0. The identity/context
  model is designed so multiple map instances from different mounts can be
  added in later stages without changing resource addressing.
