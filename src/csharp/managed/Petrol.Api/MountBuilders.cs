using System.Runtime.InteropServices;
using System.Text;

namespace Petrol;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct Vec2(float X, float Y);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct Vec4(float X, float Y, float Z, float W);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct BlendIndex4(uint X, uint Y, uint Z, uint W);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct BlendWeight4(float X, float Y, float Z, float W);

// Explicit per-atom draw range for a scene mesh. `MaterialId` indexes the mesh's
// atom material slots for source fidelity; the apply path pairs atoms with atom
// materials by index.
[StructLayout(LayoutKind.Sequential)]
public readonly record struct SceneRenderAtom(
    uint BaseVertex,
    uint TriangleCount,
    uint BaseIndex,
    uint GeometrySliceLength,
    uint MaterialId);

// Immutable snapshot produced by a resource builder. Native code receives a copy of the
// serialized payload and reconstructs owned engine-side resources from it.
public sealed class BuiltResource
{
    internal BuiltResource(ResourceType type, byte[] payload)
    {
        Type = type;
        Payload = payload;
    }

    public ResourceType Type { get; }
    internal byte[] Payload { get; }
}

public delegate BuiltResource? BuiltResourceLoader();

public sealed class ModelMaterialSlot
{
    public string Name { get; set; } = string.Empty;
    public uint FirstTriangle { get; set; }
    public uint TriangleCount { get; set; }
}

// Builds a canonical render::model::ModelAsset-shaped payload (one geometry, one topology,
// one section). Indices are a triangle list into Positions.
public sealed class ModelBuilder
{
    public const int MaxVertices = 65536;
    public const int MaxTriangles = 1_000_000;
    public const uint MaxBlendBoneIndex = 127;

    public string Name { get; set; } = string.Empty;
    public List<Vec3> Positions { get; } = new();
    public List<Vec3> Normals { get; } = new();
    public List<Vec2> Uvs { get; } = new();
    public List<Vec2> Uv1 { get; } = new();
    public List<Vec4> Colors { get; } = new();
    public List<Vec3> Binormals { get; } = new();
    public List<Vec3> Tangents { get; } = new();
    public List<BlendIndex4> BlendIndices { get; } = new();
    public List<BlendWeight4> BlendWeights { get; } = new();
    public List<uint> Indices { get; } = new();
    public List<ModelMaterialSlot> Materials { get; } = new();
    public bool HasBones { get; set; }

    public ModelBuilder AddVertex(Vec3 position)
    {
        Positions.Add(position);
        return this;
    }

    public ModelBuilder AddVertex(Vec3 position, Vec3 normal, Vec2 uv)
    {
        Positions.Add(position);
        Normals.Add(normal);
        Uvs.Add(uv);
        return this;
    }

    public ModelBuilder AddTriangle(uint a, uint b, uint c)
    {
        Indices.Add(a);
        Indices.Add(b);
        Indices.Add(c);
        return this;
    }

    public ModelMaterialSlot AddMaterial(string name, uint firstTriangle = 0, uint? triangleCount = null)
    {
        ArgumentNullException.ThrowIfNull(name);
        var total = checked((uint)(Indices.Count / 3));
        var slot = new ModelMaterialSlot
        {
            Name = name,
            FirstTriangle = firstTriangle,
            TriangleCount = triangleCount ?? (total >= firstTriangle ? total - firstTriangle : 0),
        };
        Materials.Add(slot);
        return slot;
    }

    internal readonly record struct GeometrySnapshot(
        Vec3[] Positions, Vec3[] Normals, Vec2[] Uvs, Vec2[] Uv1, Vec4[] Colors,
        Vec3[] Binormals, Vec3[] Tangents,
        BlendIndex4[] BlendIndices, BlendWeight4[] BlendWeights, bool HasBones,
        uint[] Indices, int TriangleCount);

    internal GeometrySnapshot SnapshotGeometry()
    {
        var vertexCount = Positions.Count;
        if (vertexCount == 0)
            throw new InvalidOperationException("Model geometry requires at least one vertex.");
        if (vertexCount > MaxVertices)
            throw new InvalidOperationException($"Model geometry exceeds {MaxVertices} vertices.");
        if (Normals.Count != 0 && Normals.Count != vertexCount)
            throw new InvalidOperationException("Model normals must be empty or match the vertex count.");
        if (Uvs.Count != 0 && Uvs.Count != vertexCount)
            throw new InvalidOperationException("Model UVs must be empty or match the vertex count.");
        if (Uv1.Count != 0 && Uv1.Count != vertexCount)
            throw new InvalidOperationException("Model UV1s must be empty or match the vertex count.");
        if (Colors.Count != 0 && Colors.Count != vertexCount)
            throw new InvalidOperationException("Model colors must be empty or match the vertex count.");
        if (Binormals.Count != 0 && Binormals.Count != vertexCount)
            throw new InvalidOperationException("Model binormals must be empty or match the vertex count.");
        if (Tangents.Count != 0 && Tangents.Count != vertexCount)
            throw new InvalidOperationException("Model tangents must be empty or match the vertex count.");
        if (BlendIndices.Count != 0 && BlendIndices.Count != vertexCount)
            throw new InvalidOperationException(
                "Model blend indices must be empty or match the vertex count.");
        if (BlendWeights.Count != 0 && BlendWeights.Count != vertexCount)
            throw new InvalidOperationException(
                "Model blend weights must be empty or match the vertex count.");
        if (Indices.Count == 0 || Indices.Count % 3 != 0)
            throw new InvalidOperationException("Model indices must be a non-empty triangle list.");
        if (Indices.Count / 3 > MaxTriangles)
            throw new InvalidOperationException($"Model geometry exceeds {MaxTriangles} triangles.");
        foreach (var p in Positions)
        {
            ResourceWire.RequireFinite(p.X, nameof(p.X));
            ResourceWire.RequireFinite(p.Y, nameof(p.Y));
            ResourceWire.RequireFinite(p.Z, nameof(p.Z));
        }
        foreach (var n in Normals)
        {
            ResourceWire.RequireFinite(n.X, nameof(n.X));
            ResourceWire.RequireFinite(n.Y, nameof(n.Y));
            ResourceWire.RequireFinite(n.Z, nameof(n.Z));
        }
        foreach (var uv in Uvs)
        {
            ResourceWire.RequireFinite(uv.X, nameof(uv.X));
            ResourceWire.RequireFinite(uv.Y, nameof(uv.Y));
        }
        foreach (var uv in Uv1)
        {
            ResourceWire.RequireFinite(uv.X, nameof(uv.X));
            ResourceWire.RequireFinite(uv.Y, nameof(uv.Y));
        }
        foreach (var color in Colors)
        {
            ResourceWire.RequireFinite(color.X, nameof(color.X));
            ResourceWire.RequireFinite(color.Y, nameof(color.Y));
            ResourceWire.RequireFinite(color.Z, nameof(color.Z));
            ResourceWire.RequireFinite(color.W, nameof(color.W));
        }
        foreach (var binormal in Binormals)
        {
            ResourceWire.RequireFinite(binormal.X, nameof(binormal.X));
            ResourceWire.RequireFinite(binormal.Y, nameof(binormal.Y));
            ResourceWire.RequireFinite(binormal.Z, nameof(binormal.Z));
        }
        foreach (var tangent in Tangents)
        {
            ResourceWire.RequireFinite(tangent.X, nameof(tangent.X));
            ResourceWire.RequireFinite(tangent.Y, nameof(tangent.Y));
            ResourceWire.RequireFinite(tangent.Z, nameof(tangent.Z));
        }
        foreach (var blendIndex in BlendIndices)
        {
            if (blendIndex.X > MaxBlendBoneIndex || blendIndex.Y > MaxBlendBoneIndex ||
                blendIndex.Z > MaxBlendBoneIndex || blendIndex.W > MaxBlendBoneIndex)
                throw new InvalidOperationException(
                    $"Model blend indices must be in 0..{MaxBlendBoneIndex}.");
        }
        foreach (var blendWeight in BlendWeights)
        {
            ResourceWire.RequireFinite(blendWeight.X, nameof(blendWeight.X));
            ResourceWire.RequireFinite(blendWeight.Y, nameof(blendWeight.Y));
            ResourceWire.RequireFinite(blendWeight.Z, nameof(blendWeight.Z));
            ResourceWire.RequireFinite(blendWeight.W, nameof(blendWeight.W));
        }
        foreach (var index in Indices)
        {
            if (index >= (uint)vertexCount)
                throw new InvalidOperationException("Model index is out of range.");
        }
        return new GeometrySnapshot(
            Positions.ToArray(),
            Normals.ToArray(),
            Uvs.ToArray(),
            Uv1.ToArray(),
            Colors.ToArray(),
            Binormals.ToArray(),
            Tangents.ToArray(),
            BlendIndices.ToArray(),
            BlendWeights.ToArray(),
            HasBones,
            Indices.ToArray(),
            Indices.Count / 3);
    }

    internal void WriteSlot(BinaryWriter writer, ModelMaterialSlot slot, uint triangleCount)
    {
        if (slot.FirstTriangle > triangleCount ||
            slot.TriangleCount > triangleCount - slot.FirstTriangle)
            throw new InvalidOperationException("Model material slot triangle range is out of bounds.");
        ResourceWire.WriteString(writer, slot.Name);
        writer.Write(slot.FirstTriangle);
        writer.Write(slot.TriangleCount);
    }

    internal List<ModelMaterialSlot> ResolveMaterialSlots(int triangleCount)
    {
        if (Materials.Count == 0)
        {
            return new List<ModelMaterialSlot>
            {
                new() { Name = "default", FirstTriangle = 0, TriangleCount = (uint)triangleCount },
            };
        }
        var slots = new List<ModelMaterialSlot>(Materials.Count);
        foreach (var slot in Materials)
        {
            ArgumentNullException.ThrowIfNull(slot);
            if (slot.FirstTriangle > (uint)triangleCount ||
                slot.TriangleCount > (uint)triangleCount - slot.FirstTriangle)
                throw new InvalidOperationException("Model material slot triangle range is out of bounds.");
            slots.Add(slot);
        }
        return slots;
    }

    internal static void WriteGeometryBody(BinaryWriter writer, GeometrySnapshot geometry)
    {
        writer.Write((uint)geometry.Positions.Length);
        foreach (var p in geometry.Positions)
        {
            writer.Write(p.X);
            writer.Write(p.Y);
            writer.Write(p.Z);
        }
        writer.Write((uint)geometry.Normals.Length);
        foreach (var n in geometry.Normals)
        {
            writer.Write(n.X);
            writer.Write(n.Y);
            writer.Write(n.Z);
        }
        writer.Write((uint)geometry.Uvs.Length);
        foreach (var uv in geometry.Uvs)
        {
            writer.Write(uv.X);
            writer.Write(uv.Y);
        }
        writer.Write((uint)geometry.TriangleCount);
        foreach (var index in geometry.Indices)
            writer.Write(index);
        // Optional advanced-channel extension. Omitted when empty/default so existing
        // geometry bodies keep their exact wire prefix and bytes.
        var writeGex1 = geometry.Binormals.Length != 0 || geometry.Tangents.Length != 0 ||
                        geometry.BlendIndices.Length != 0 || geometry.BlendWeights.Length != 0 ||
                        geometry.HasBones || geometry.Uv1.Length != 0 || geometry.Colors.Length != 0;
        if (writeGex1)
        {
            writer.Write(ResourceWire.GeometryExtensionTag);
            writer.Write((uint)geometry.Binormals.Length);
            foreach (var binormal in geometry.Binormals)
            {
                writer.Write(binormal.X);
                writer.Write(binormal.Y);
                writer.Write(binormal.Z);
            }
            writer.Write((uint)geometry.Tangents.Length);
            foreach (var tangent in geometry.Tangents)
            {
                writer.Write(tangent.X);
                writer.Write(tangent.Y);
                writer.Write(tangent.Z);
            }
            writer.Write((uint)geometry.BlendIndices.Length);
            foreach (var blendIndex in geometry.BlendIndices)
            {
                writer.Write(blendIndex.X);
                writer.Write(blendIndex.Y);
                writer.Write(blendIndex.Z);
                writer.Write(blendIndex.W);
            }
            writer.Write((uint)geometry.BlendWeights.Length);
            foreach (var blendWeight in geometry.BlendWeights)
            {
                writer.Write(blendWeight.X);
                writer.Write(blendWeight.Y);
                writer.Write(blendWeight.Z);
                writer.Write(blendWeight.W);
            }
            writer.Write((byte)(geometry.HasBones ? 1 : 0));
        }
        if (geometry.Uv1.Length != 0 || geometry.Colors.Length != 0)
        {
            writer.Write(ResourceWire.GeometryExtensionTag2);
            writer.Write((uint)geometry.Uv1.Length);
            foreach (var uv in geometry.Uv1)
            {
                writer.Write(uv.X);
                writer.Write(uv.Y);
            }
            writer.Write((uint)geometry.Colors.Length);
            foreach (var color in geometry.Colors)
            {
                writer.Write(color.X);
                writer.Write(color.Y);
                writer.Write(color.Z);
                writer.Write(color.W);
            }
        }
    }

    public BuiltResource Build()
    {
        var geometry = SnapshotGeometry();
        var slots = ResolveMaterialSlots(geometry.TriangleCount);
        return ResourceWire.Serialize(ResourceType.Model, writer =>
        {
            ResourceWire.WriteString(writer, Name);
            WriteGeometryBody(writer, geometry);
            writer.Write((uint)slots.Count);
            foreach (var slot in slots)
                WriteSlot(writer, slot, (uint)geometry.TriangleCount);
        });
    }
}

// Builds a CPU texture payload (width/height/format/bytes). Supported formats are
// rgba8, bgra8, rgb8, r8 and rgba32f.
public sealed class TextureBuilder
{
    public const int MaxDimension = 16384;

    private byte[] _pixels = Array.Empty<byte>();

    public int Width { get; set; }
    public int Height { get; set; }
    public string Format { get; set; } = "rgba8";
    public int ByteCount => _pixels.Length;
    public ReadOnlySpan<byte> Pixels => _pixels;

    public TextureBuilder SetSize(int width, int height)
    {
        Width = width;
        Height = height;
        return this;
    }

    public TextureBuilder SetFormat(string format)
    {
        ArgumentNullException.ThrowIfNull(format);
        Format = format;
        return this;
    }

    public TextureBuilder SetPixels(ReadOnlySpan<byte> pixels)
    {
        _pixels = pixels.ToArray();
        return this;
    }

    public TextureBuilder SetPixels(byte[] pixels)
    {
        ArgumentNullException.ThrowIfNull(pixels);
        _pixels = (byte[])pixels.Clone();
        return this;
    }

    internal static int BytesPerPixel(string format) => format switch
    {
        "rgba8" or "bgra8" => 4,
        "rgb8" => 3,
        "r8" => 1,
        "rgba32f" => 16,
        _ => throw new ArgumentException($"Unsupported texture format '{format}'.", nameof(format)),
    };

    public BuiltResource Build()
    {
        if (Width <= 0 || Width > MaxDimension)
            throw new InvalidOperationException($"Texture width must be in 1..{MaxDimension}.");
        if (Height <= 0 || Height > MaxDimension)
            throw new InvalidOperationException($"Texture height must be in 1..{MaxDimension}.");
        if (string.IsNullOrEmpty(Format))
            throw new InvalidOperationException("Texture format must not be empty.");
        var bytesPerPixel = BytesPerPixel(Format);
        var expected = checked((long)Width * Height * bytesPerPixel);
        if (expected > ResourceWire.MaxPayloadBytes)
            throw new InvalidOperationException("Texture payload exceeds the resource size limit.");
        if (_pixels.Length != expected)
            throw new InvalidOperationException(
                $"Texture payload has {_pixels.Length} bytes; expected {expected} for {Width}x{Height} {Format}.");
        var pixels = _pixels;
        return ResourceWire.Serialize(ResourceType.Texture, writer =>
        {
            ResourceWire.WriteString(writer, Format);
            writer.Write((uint)Width);
            writer.Write((uint)Height);
            writer.Write((uint)pixels.Length);
            writer.Write(pixels);
        });
    }
}

// A named material parameter (1..4 components) carried by the MAT2 material extension.
public readonly record struct MaterialParameter(string Name, int Components, Vec4 Values);

// Builds a canonical core::SceneAssetMaterial.
public sealed class MaterialBuilder
{
    private const int MaxMaterialFlags = 256;
    private const int MaxMaterialParameters = 256;
    private readonly List<KeyValuePair<string, string>> _textures = new();
    private readonly List<string> _flags = new();
    private readonly List<MaterialParameter> _parameters = new();

    public string Name { get; set; } = string.Empty;
    public ulong TemplateHash { get; set; }
    public string Shader { get; set; } = string.Empty;
    public float Intensity { get; set; } = 1.0f;
    public float AlphaRef { get; set; } = 0.5f;
    public bool ColorPass { get; set; } = true;
    public IReadOnlyList<KeyValuePair<string, string>> Textures => _textures;
    public IReadOnlyList<string> Flags => _flags;
    public IReadOnlyList<MaterialParameter> Parameters => _parameters;

    public MaterialBuilder() { }

    public MaterialBuilder(string name)
    {
        Name = name;
    }

    public MaterialBuilder SetTexture(string slot, string resourcePath)
    {
        ArgumentNullException.ThrowIfNull(slot);
        ArgumentNullException.ThrowIfNull(resourcePath);
        for (var i = 0; i < _textures.Count; i++)
        {
            if (_textures[i].Key == slot)
            {
                _textures[i] = new KeyValuePair<string, string>(slot, resourcePath);
                return this;
            }
        }
        _textures.Add(new KeyValuePair<string, string>(slot, resourcePath));
        return this;
    }

    public MaterialBuilder SetTemplateHash(ulong templateHash)
    {
        TemplateHash = templateHash;
        return this;
    }

    public MaterialBuilder SetShader(string shaderName)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(shaderName);
        Shader = shaderName;
        return this;
    }

    public MaterialBuilder SetFlag(string flag)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(flag);
        if (!_flags.Contains(flag))
            _flags.Add(flag);
        return this;
    }

    public MaterialBuilder AddFlag(string flag) => SetFlag(flag);

    public MaterialBuilder SetParameter(string name, float value) =>
        SetParameterCore(name, 1, new Vec4(value, 0f, 0f, 0f));

    public MaterialBuilder SetParameter(string name, Vec2 value) =>
        SetParameterCore(name, 2, new Vec4(value.X, value.Y, 0f, 0f));

    public MaterialBuilder SetParameter(string name, Vec3 value) =>
        SetParameterCore(name, 3, new Vec4(value.X, value.Y, value.Z, 0f));

    public MaterialBuilder SetParameter(string name, Vec4 value) =>
        SetParameterCore(name, 4, value);

    private MaterialBuilder SetParameterCore(string name, int components, Vec4 values)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        ResourceWire.RequireFinite(values.X, nameof(values.X));
        ResourceWire.RequireFinite(values.Y, nameof(values.Y));
        ResourceWire.RequireFinite(values.Z, nameof(values.Z));
        ResourceWire.RequireFinite(values.W, nameof(values.W));
        for (var i = 0; i < _parameters.Count; i++)
        {
            if (_parameters[i].Name == name)
            {
                _parameters[i] = new MaterialParameter(name, components, values);
                return this;
            }
        }
        _parameters.Add(new MaterialParameter(name, components, values));
        return this;
    }

    public MaterialBuilder SetIntensity(float intensity)
    {
        Intensity = intensity;
        return this;
    }

    public MaterialBuilder SetAlphaRef(float alphaRef)
    {
        AlphaRef = alphaRef;
        return this;
    }

    public MaterialBuilder SetColorPass(bool colorPass)
    {
        ColorPass = colorPass;
        return this;
    }

    internal void Validate()
    {
        ResourceWire.ValidateString(Name);
        ResourceWire.ValidateString(Shader);
        ResourceWire.RequireFinite(Intensity, nameof(Intensity));
        ResourceWire.RequireFinite(AlphaRef, nameof(AlphaRef));
        if (_textures.Count > ResourceWire.MaxMaterialTextures)
            throw new InvalidOperationException("Material has too many texture references.");
        foreach (var texture in _textures)
        {
            ResourceWire.ValidateString(texture.Key);
            ResourceWire.ValidateString(texture.Value);
        }
        if (_flags.Count > MaxMaterialFlags)
            throw new InvalidOperationException("Material has too many flags.");
        foreach (var flag in _flags)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(flag);
            ResourceWire.ValidateString(flag);
        }
        if (_parameters.Count > MaxMaterialParameters)
            throw new InvalidOperationException("Material has too many parameters.");
        foreach (var parameter in _parameters)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(parameter.Name);
            ResourceWire.ValidateString(parameter.Name);
            if (parameter.Components is < 1 or > 4)
                throw new InvalidOperationException("Material parameter component count must be 1..4.");
            ResourceWire.RequireFinite(parameter.Values.X, nameof(parameter.Values.X));
            if (parameter.Components >= 2)
                ResourceWire.RequireFinite(parameter.Values.Y, nameof(parameter.Values.Y));
            if (parameter.Components >= 3)
                ResourceWire.RequireFinite(parameter.Values.Z, nameof(parameter.Values.Z));
            if (parameter.Components >= 4)
                ResourceWire.RequireFinite(parameter.Values.W, nameof(parameter.Values.W));
        }
    }

    internal void WriteBody(BinaryWriter writer)
    {
        Validate();
        ResourceWire.WriteString(writer, Name);
        writer.Write(TemplateHash);
        writer.Write((uint)_textures.Count);
        foreach (var texture in _textures)
        {
            ResourceWire.WriteString(writer, texture.Key);
            ResourceWire.WriteString(writer, texture.Value);
        }
        writer.Write(Intensity);
        writer.Write(AlphaRef);
        writer.Write((byte)(ColorPass ? 1 : 0));
        if (!string.IsNullOrEmpty(Shader) || _flags.Count != 0 || _parameters.Count != 0)
        {
            writer.Write(new[] { (byte)'M', (byte)'A', (byte)'T', (byte)'2' });
            ResourceWire.WriteString(writer, Shader);
            writer.Write((uint)_flags.Count);
            foreach (var flag in _flags)
                ResourceWire.WriteString(writer, flag);
            writer.Write((uint)_parameters.Count);
            foreach (var parameter in _parameters)
            {
                ResourceWire.WriteString(writer, parameter.Name);
                writer.Write((byte)parameter.Components);
                writer.Write(parameter.Values.X);
                if (parameter.Components >= 2) writer.Write(parameter.Values.Y);
                if (parameter.Components >= 3) writer.Write(parameter.Values.Z);
                if (parameter.Components >= 4) writer.Write(parameter.Values.W);
            }
        }
    }

    public BuiltResource Build() => ResourceWire.Serialize(ResourceType.Material, WriteBody);
}

public enum SceneAssetKind
{
    Unit = 0,
    Scene = 1,
    Prefab = 2,
}

public enum SceneLightKind
{
    Omni = 0,
    Directional = 1,
    ClippedOmni = 2,
    AmbientCube = 3,
    Spot = 4,
}

public enum SceneColliderShape
{
    FromMeshBounds = 0,
    TriangleMesh = 1,
    Box = 2,
    Sphere = 3,
    Capsule = 4,
    ConvexHull = 5,
    Unsupported = 6,
}

public enum AnimationInterpolation : byte
{
    Step = 0,
    Linear = 1,
    CubicHermite = 2,
}

public readonly record struct AnimationVec3Key(float Time, Vec3 Value);
public readonly record struct AnimationQuatKey(float Time, Quat Value);

// Builds one animation::Track. Position/rotation keys are sampled by the object
// animation runtime; scale keys, target metadata, interpolation and flags are
// preserved verbatim on the wire.
public sealed class AnimationTrackBuilder
{
    public const int MaxKeys = 65536;

    public ulong BoneNameHash { get; set; }
    public string TargetName { get; set; } = string.Empty;
    public AnimationInterpolation Interpolation { get; set; } = AnimationInterpolation.CubicHermite;
    public float StartTime { get; set; }
    public float Duration { get; set; }
    public bool Loop { get; set; }
    public bool Enabled { get; set; } = true;
    public List<AnimationVec3Key> PositionKeys { get; } = new();
    public List<AnimationQuatKey> RotationKeys { get; } = new();
    public List<AnimationVec3Key> ScaleKeys { get; } = new();

    public AnimationTrackBuilder AddPositionKey(float time, Vec3 value)
    {
        PositionKeys.Add(new AnimationVec3Key(time, value));
        return this;
    }

    public AnimationTrackBuilder AddRotationKey(float time, Quat value)
    {
        RotationKeys.Add(new AnimationQuatKey(time, value));
        return this;
    }

    public AnimationTrackBuilder AddScaleKey(float time, Vec3 value)
    {
        ScaleKeys.Add(new AnimationVec3Key(time, value));
        return this;
    }

    internal TrackSnapshot Snapshot()
    {
        if (!Enum.IsDefined(Interpolation))
            throw new InvalidOperationException("Unknown animation interpolation.");
        ResourceWire.ValidateString(TargetName);
        ResourceWire.RequireFinite(StartTime, nameof(StartTime));
        ResourceWire.RequireFinite(Duration, nameof(Duration));
        if (PositionKeys.Count > MaxKeys || RotationKeys.Count > MaxKeys || ScaleKeys.Count > MaxKeys)
            throw new InvalidOperationException($"Animation track exceeds {MaxKeys} keys per channel.");

        var position = new TranslationKeySnapshot[PositionKeys.Count];
        for (var i = 0; i < PositionKeys.Count; i++)
        {
            var key = PositionKeys[i];
            ResourceWire.RequireFinite(key.Time, nameof(key.Time));
            ResourceWire.RequireFinite(key.Value.X, nameof(key.Value.X));
            ResourceWire.RequireFinite(key.Value.Y, nameof(key.Value.Y));
            ResourceWire.RequireFinite(key.Value.Z, nameof(key.Value.Z));
            position[i] = new TranslationKeySnapshot(key.Time, key.Value.X, key.Value.Y, key.Value.Z);
        }
        var rotation = new RotationKeySnapshot[RotationKeys.Count];
        for (var i = 0; i < RotationKeys.Count; i++)
        {
            var key = RotationKeys[i];
            ResourceWire.RequireFinite(key.Time, nameof(key.Time));
            ResourceWire.RequireFinite(key.Value.X, nameof(key.Value.X));
            ResourceWire.RequireFinite(key.Value.Y, nameof(key.Value.Y));
            ResourceWire.RequireFinite(key.Value.Z, nameof(key.Value.Z));
            ResourceWire.RequireFinite(key.Value.W, nameof(key.Value.W));
            rotation[i] = new RotationKeySnapshot(key.Time, key.Value.X, key.Value.Y,
                key.Value.Z, key.Value.W);
        }
        var scale = new ScaleKeySnapshot[ScaleKeys.Count];
        for (var i = 0; i < ScaleKeys.Count; i++)
        {
            var key = ScaleKeys[i];
            ResourceWire.RequireFinite(key.Time, nameof(key.Time));
            ResourceWire.RequireFinite(key.Value.X, nameof(key.Value.X));
            ResourceWire.RequireFinite(key.Value.Y, nameof(key.Value.Y));
            ResourceWire.RequireFinite(key.Value.Z, nameof(key.Value.Z));
            scale[i] = new ScaleKeySnapshot(key.Time, key.Value.X, key.Value.Y, key.Value.Z);
        }
        return new TrackSnapshot(
            BoneNameHash,
            position,
            rotation,
            scale,
            TargetName ?? string.Empty,
            Interpolation,
            StartTime,
            Duration,
            Loop,
            Enabled);
    }
}

public sealed class SceneObjectAnimationBuilder
{
    public string Node { get; set; } = string.Empty;
    public AnimationTrackBuilder Position { get; set; } = new();
    public AnimationTrackBuilder Rotation { get; set; } = new();

    internal ObjectAnimationSnapshot Snapshot()
    {
        ResourceWire.ValidateString(Node);
        ArgumentNullException.ThrowIfNull(Position);
        ArgumentNullException.ThrowIfNull(Rotation);
        return new ObjectAnimationSnapshot(Node ?? string.Empty, Position.Snapshot(), Rotation.Snapshot());
    }
}

public sealed class SceneTransform
{
    public Vec3 Position { get; set; }
    public Quat Rotation { get; set; } = Quat.Identity;
    public Vec3 Scale { get; set; } = new(1f, 1f, 1f);
}

public sealed class SceneMaterialGroupBuilder
{
    public string Name { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public List<string> Nodes { get; } = new();
}

public sealed class SceneBoneBuilder
{
    private float[] _localTransform = ResourceWire.IdentityMatrix();

    public string Name { get; set; } = string.Empty;
    public int ParentIndex { get; set; } = -1;
    public float[] LocalTransform
    {
        get => _localTransform;
        set => _localTransform = value ?? throw new ArgumentNullException(nameof(value));
    }

    public SceneBoneBuilder SetLocalTransform(ReadOnlySpan<float> values)
    {
        if (values.Length != 16)
            throw new ArgumentException("Bone local transform must have 16 values.", nameof(values));
        _localTransform = values.ToArray();
        return this;
    }

    internal BoneSnapshot Snapshot(int boneCount)
    {
        ResourceWire.ValidateString(Name);
        if (ParentIndex < -1 || ParentIndex >= boneCount)
            throw new InvalidOperationException("Scene skeleton bone parent index is out of range.");
        return new BoneSnapshot(
            Name ?? string.Empty,
            ParentIndex,
            ResourceWire.SnapshotMatrix(LocalTransform, nameof(LocalTransform)));
    }
}

public sealed class SceneGraphicGroupBuilder
{
    public string Name { get; set; } = string.Empty;
    public bool Enabled { get; set; } = true;
    public List<string> Nodes { get; } = new();

    internal GraphicGroupSnapshot Snapshot()
    {
        ResourceWire.ValidateString(Name);
        if (Nodes.Count > ResourceWire.MaxSceneGroupNodes)
            throw new InvalidOperationException("Scene graphic group has too many nodes.");
        var nodes = new string[Nodes.Count];
        for (var i = 0; i < nodes.Length; i++)
        {
            ResourceWire.ValidateString(Nodes[i]);
            nodes[i] = Nodes[i] ?? string.Empty;
        }
        return new GraphicGroupSnapshot(Name ?? string.Empty, Enabled, nodes);
    }
}

public sealed class SceneAnimationGroupBuilder
{
    public string Name { get; set; } = string.Empty;
    public List<string> Nodes { get; } = new();

    internal AnimationGroupSnapshot Snapshot()
    {
        ResourceWire.ValidateString(Name);
        if (Nodes.Count > ResourceWire.MaxSceneGroupNodes)
            throw new InvalidOperationException("Scene animation group has too many nodes.");
        var nodes = new string[Nodes.Count];
        for (var i = 0; i < nodes.Length; i++)
        {
            ResourceWire.ValidateString(Nodes[i]);
            nodes[i] = Nodes[i] ?? string.Empty;
        }
        return new AnimationGroupSnapshot(Name ?? string.Empty, nodes);
    }
}

public sealed class SceneSkinningBuilder
{
    private float[] _globalSkinTransform = ResourceWire.IdentityMatrix();

    public bool Active { get; set; }
    public string RootBoneNode { get; set; } = string.Empty;
    public List<string> BoneNodes { get; } = new();
    public List<float[]> InverseBindPoses { get; } = new();
    public float[] GlobalSkinTransform
    {
        get => _globalSkinTransform;
        set => _globalSkinTransform = value ?? throw new ArgumentNullException(nameof(value));
    }
    public List<List<uint>> BoneMappings { get; } = new();
    public float SkinBlend { get; set; } = 1.0f;

    public SceneSkinningBuilder SetGlobalSkinTransform(ReadOnlySpan<float> values)
    {
        if (values.Length != 16)
            throw new ArgumentException("Global skin transform must have 16 values.", nameof(values));
        _globalSkinTransform = values.ToArray();
        return this;
    }

    public SceneSkinningBuilder AddBone(string nodeName, float[] inverseBindPose)
    {
        ArgumentNullException.ThrowIfNull(nodeName);
        ArgumentNullException.ThrowIfNull(inverseBindPose);
        BoneNodes.Add(nodeName);
        InverseBindPoses.Add(inverseBindPose);
        return this;
    }

    public SceneSkinningBuilder AddBoneMapping(params uint[] mapping)
    {
        ArgumentNullException.ThrowIfNull(mapping);
        BoneMappings.Add(new List<uint>(mapping));
        return this;
    }

    internal static SkinSnapshot EmptySnapshot => new(
        false,
        string.Empty,
        Array.Empty<string>(),
        Array.Empty<float[]>(),
        ResourceWire.IdentityMatrix(),
        Array.Empty<uint[]>(),
        1.0f);

    internal SkinSnapshot Snapshot()
    {
        ResourceWire.ValidateString(RootBoneNode);
        if (BoneNodes.Count > ResourceWire.MaxSceneSkinBones ||
            InverseBindPoses.Count > ResourceWire.MaxSceneSkinBones)
            throw new InvalidOperationException("Scene skinning has too many bones or inverse bind poses.");
        if (BoneNodes.Count != InverseBindPoses.Count)
            throw new InvalidOperationException(
                "Scene skinning bone count must match inverse bind pose count.");
        ResourceWire.RequireFinite(SkinBlend, nameof(SkinBlend));

        var bones = new string[BoneNodes.Count];
        for (var i = 0; i < bones.Length; i++)
        {
            ResourceWire.ValidateString(BoneNodes[i]);
            bones[i] = BoneNodes[i] ?? string.Empty;
        }
        var poses = new float[BoneNodes.Count][];
        for (var i = 0; i < poses.Length; i++)
            poses[i] = ResourceWire.SnapshotMatrix(InverseBindPoses[i], "InverseBindPoses");

        if (BoneMappings.Count > ResourceWire.MaxSceneSkinMappings)
            throw new InvalidOperationException("Scene skinning has too many bone mappings.");
        var mappings = new uint[BoneMappings.Count][];
        for (var i = 0; i < mappings.Length; i++)
        {
            var source = BoneMappings[i] ?? throw new InvalidOperationException(
                "Scene skinning bone mapping must not be null.");
            if (source.Count > ResourceWire.MaxSceneSkinMappingBones)
                throw new InvalidOperationException("Scene skinning bone mapping is too long.");
            var mapping = new uint[source.Count];
            for (var j = 0; j < mapping.Length; j++)
            {
                var bone = source[j];
                if (bone >= (uint)BoneNodes.Count)
                    throw new InvalidOperationException("Scene skinning bone mapping index is out of range.");
                mapping[j] = bone;
            }
            mappings[i] = mapping;
        }
        return new SkinSnapshot(
            Active,
            RootBoneNode ?? string.Empty,
            bones,
            poses,
            ResourceWire.SnapshotMatrix(GlobalSkinTransform, nameof(GlobalSkinTransform)),
            mappings,
            SkinBlend);
    }
}

public sealed class SceneConstraintBuilder
{
    public string Name { get; set; } = string.Empty;
    public string Type { get; set; } = string.Empty;
    public string BodyA { get; set; } = string.Empty;
    public string BodyB { get; set; } = string.Empty;
    public string PivotNode { get; set; } = string.Empty;
    public string TwistAxisNode { get; set; } = string.Empty;
    public byte TwistAxisKind { get; set; } = 1;
    public string PlaneAxisNode { get; set; } = string.Empty;
    public byte PlaneAxisKind { get; set; }
    public float TwistMin { get; set; } = -180f;
    public float TwistMax { get; set; } = 180f;
    public float ConeY { get; set; }
    public float ConeZ { get; set; }
    public float MinAngle { get; set; } = -180f;
    public float MaxAngle { get; set; } = 180f;
    public float MinRestitution { get; set; }
    public float MaxRestitution { get; set; }
    public float Damping { get; set; }
    public float SpringConstant { get; set; }
    public float TwistFreedom { get; set; }
    public float ConeFreedom { get; set; }
    public float Projection { get; set; }
    public bool Enabled { get; set; }

    internal ConstraintSnapshot Snapshot()
    {
        foreach (var value in new[] { Name, Type, BodyA, BodyB, PivotNode, TwistAxisNode, PlaneAxisNode })
            ResourceWire.ValidateString(value);
        foreach (var (value, label) in new[]
                 {
                     (TwistMin, nameof(TwistMin)), (TwistMax, nameof(TwistMax)),
                     (ConeY, nameof(ConeY)), (ConeZ, nameof(ConeZ)),
                     (MinAngle, nameof(MinAngle)), (MaxAngle, nameof(MaxAngle)),
                     (MinRestitution, nameof(MinRestitution)),
                     (MaxRestitution, nameof(MaxRestitution)),
                     (Damping, nameof(Damping)), (SpringConstant, nameof(SpringConstant)),
                     (TwistFreedom, nameof(TwistFreedom)), (ConeFreedom, nameof(ConeFreedom)),
                     (Projection, nameof(Projection)),
                 })
            ResourceWire.RequireFinite(value, label);
        return new ConstraintSnapshot(
            Name ?? string.Empty,
            Type ?? string.Empty,
            BodyA ?? string.Empty,
            BodyB ?? string.Empty,
            PivotNode ?? string.Empty,
            TwistAxisNode ?? string.Empty,
            TwistAxisKind,
            PlaneAxisNode ?? string.Empty,
            PlaneAxisKind,
            TwistMin,
            TwistMax,
            ConeY,
            ConeZ,
            MinAngle,
            MaxAngle,
            MinRestitution,
            MaxRestitution,
            Damping,
            SpringConstant,
            TwistFreedom,
            ConeFreedom,
            Projection,
            Enabled);
    }
}

public sealed class SceneNodeBuilder
{
    public string Name { get; set; } = string.Empty;
    public int ParentIndex { get; set; } = -1;
    public SceneTransform Local { get; } = new();
    public bool Visible { get; set; } = true;
    public bool ShadowCaster { get; set; }
    public int LodGroup { get; set; } = -1;
    public int LodIndex { get; set; }
    public float MaxDistance { get; set; } = 3.4e38f;
}

public sealed class SceneMeshBuilder
{
    public string Node { get; set; } = string.Empty;
    public string Resource { get; set; } = string.Empty;
    public uint SectionIndex { get; set; }
    public ModelBuilder? Geometry { get; set; }
    public SceneTransform Local { get; } = new();
    public bool Enabled { get; set; } = true;
    public bool LinkNode { get; set; } = true;
    public bool ShadowCaster { get; set; }
    public int LodGroup { get; set; } = -1;
    public int LodIndex { get; set; }
    public float MaxDistance { get; set; } = 3.4e38f;
    public List<MaterialBuilder> AtomMaterials { get; } = new();
    // Optional per-atom material resource paths (resolved via the neutral material provider).
    public List<string> AtomMaterialResources { get; } = new();
    // Optional explicit per-atom draw ranges. When empty the apply path either resolves
    // atoms from the referenced model or synthesizes one whole-mesh atom.
    public List<SceneRenderAtom> RenderAtoms { get; } = new();
    public SceneSkinningBuilder Skin { get; set; } = new();
}

public sealed class SceneLightBuilder
{
    public string Node { get; set; } = string.Empty;
    public SceneLightKind Kind { get; set; } = SceneLightKind.Omni;
    public bool Enabled { get; set; } = true;
    public Vec3 Color { get; set; } = new(1f, 1f, 1f);
    public float Multiplier { get; set; } = 1f;
    public float NearRange { get; set; }
    public float FarRange { get; set; } = 1000f;
    public float SpotAngleStartDeg { get; set; }
    public float SpotAngleEndDeg { get; set; } = 45f;
    public bool Specular { get; set; } = true;
    public bool ShadowCaster { get; set; }
}

public sealed class SceneColliderShapeBuilder
{
    public SceneColliderShape Shape { get; set; } = SceneColliderShape.FromMeshBounds;
    public string GeometryNode { get; set; } = string.Empty;
    public Vec3 Center { get; set; }
    public Vec3 HalfExtents { get; set; }
    public float Radius { get; set; }
    public float HalfHeight { get; set; }
    public Quat Rotation { get; set; } = Quat.Identity;
    public Vec3 GeometryScale { get; set; } = new(1f, 1f, 1f);
    // Optional collision-only CPU geometry/topology embedded in the shape descriptor.
    public ModelBuilder? Geometry { get; set; }
    public float Mass { get; set; }
}

public sealed class SceneColliderBuilder
{
    public string Name { get; set; } = string.Empty;
    public string AttachNode { get; set; } = string.Empty;
    public bool HasAttachNode { get; set; }
    public string TemplateName { get; set; } = string.Empty;
    public string CollisionClass { get; set; } = string.Empty;
    public int CollisionGroup { get; set; } = -1;
    public uint CollidesWithMask { get; set; } = 0xFFFFFFFFu;
    public bool HasCollisionGroups { get; set; }
    public bool Enabled { get; set; } = true;
    public bool Dynamic { get; set; }
    public bool NoCollision { get; set; }
    public bool Keyframed { get; set; }
    public bool EditorOnly { get; set; }
    public bool IsTrigger { get; set; }
    public bool CollidesWithMover { get; set; } = true;
    public List<ulong> RayTypes { get; } = new();
    public List<ulong> RemovedRayTypes { get; } = new();
    public float Friction { get; set; } = -1f;
    public float Restitution { get; set; } = -1f;
    public float LinearDamping { get; set; } = -1f;
    public float AngularDamping { get; set; } = -1f;
    public bool GivesStandingVelocity { get; set; }
    public bool TakesMoverForce { get; set; }
    public bool Sweep { get; set; }
    public bool TwoSided { get; set; }
    public bool CollidesWithWheels { get; set; } = true;
    public bool GetStandingWeight { get; set; }
    public bool MinorBody { get; set; }
    public bool Findable { get; set; }
    public bool Editable { get; set; }
    public bool CollidesWithCloth { get; set; }
    public bool Hardware { get; set; }
    public bool Synchronized { get; set; } = true;
    public int CollisionScriptFilter { get; set; } = -1;
    public float CollisionScriptQuietTime { get; set; }
    public float WindCoefficient { get; set; }
    public float WaterDensity { get; set; }
    public List<SceneColliderShapeBuilder> Shapes { get; } = new();

    internal ColliderSnapshot Snapshot()
    {
        ResourceWire.ValidateString(Name);
        ResourceWire.ValidateString(AttachNode);
        ResourceWire.ValidateString(TemplateName);
        ResourceWire.ValidateString(CollisionClass);
        ResourceWire.RequireFinite(Friction, nameof(Friction));
        ResourceWire.RequireFinite(Restitution, nameof(Restitution));
        ResourceWire.RequireFinite(LinearDamping, nameof(LinearDamping));
        ResourceWire.RequireFinite(AngularDamping, nameof(AngularDamping));
        ResourceWire.RequireFinite(CollisionScriptQuietTime, nameof(CollisionScriptQuietTime));
        ResourceWire.RequireFinite(WindCoefficient, nameof(WindCoefficient));
        ResourceWire.RequireFinite(WaterDensity, nameof(WaterDensity));
        if (RayTypes.Count > ResourceWire.MaxSceneRayTypes ||
            RemovedRayTypes.Count > ResourceWire.MaxSceneRayTypes)
            throw new InvalidOperationException("Scene collider has too many ray types.");
        if (Shapes.Count > ResourceWire.MaxSceneShapes)
            throw new InvalidOperationException("Scene collider has too many shapes.");

        var shapes = new ColliderShapeSnapshot[Shapes.Count];
        for (var i = 0; i < shapes.Length; i++)
        {
            var shape = Shapes[i] ?? throw new InvalidOperationException(
                "Scene collider shape must not be null.");
            if (!Enum.IsDefined(shape.Shape))
                throw new InvalidOperationException("Unknown scene collider shape.");
            ResourceWire.ValidateString(shape.GeometryNode);
            ResourceWire.RequireFinite(shape.Center, nameof(shape.Center));
            ResourceWire.RequireFinite(shape.HalfExtents, nameof(shape.HalfExtents));
            ResourceWire.RequireFinite(shape.Radius, nameof(shape.Radius));
            ResourceWire.RequireFinite(shape.HalfHeight, nameof(shape.HalfHeight));
            ResourceWire.RequireFinite(shape.Rotation, nameof(shape.Rotation));
            ResourceWire.RequireFinite(shape.GeometryScale, nameof(shape.GeometryScale));
            ResourceWire.RequireFinite(shape.Mass, nameof(shape.Mass));
            if (shape.Geometry is not null &&
                shape.Shape != SceneColliderShape.TriangleMesh &&
                shape.Shape != SceneColliderShape.ConvexHull)
                throw new InvalidOperationException(
                    "Embedded collider geometry requires TriangleMesh or ConvexHull shape.");
            shapes[i] = new ColliderShapeSnapshot(
                shape.Shape,
                shape.GeometryNode ?? string.Empty,
                shape.Center,
                shape.HalfExtents,
                shape.Radius,
                shape.HalfHeight,
                shape.Rotation,
                shape.GeometryScale,
                shape.Mass,
                shape.Geometry?.SnapshotGeometry());
        }

        return new ColliderSnapshot(
            Name ?? string.Empty,
            AttachNode ?? string.Empty,
            HasAttachNode,
            TemplateName ?? string.Empty,
            CollisionClass ?? string.Empty,
            CollisionGroup,
            CollidesWithMask,
            HasCollisionGroups,
            Enabled,
            Dynamic,
            NoCollision,
            Keyframed,
            EditorOnly,
            IsTrigger,
            CollidesWithMover,
            RayTypes.ToArray(),
            RemovedRayTypes.ToArray(),
            Friction,
            Restitution,
            LinearDamping,
            AngularDamping,
            GivesStandingVelocity,
            TakesMoverForce,
            Sweep,
            TwoSided,
            CollidesWithWheels,
            GetStandingWeight,
            MinorBody,
            Findable,
            Editable,
            CollidesWithCloth,
            Hardware,
            Synchronized,
            CollisionScriptFilter,
            CollisionScriptQuietTime,
            WindCoefficient,
            WaterDensity,
            shapes);
    }
}

public readonly record struct EntityRef(uint LocalId);

// Typed component property builder. Property values use the same variant order as the
// native core::ScenePropertyValue descriptor.
public sealed class SceneComponentBuilder
{
    internal enum PropertyKind : byte
    {
        Bool = 0,
        Int64 = 1,
        Float = 2,
        String = 3,
        Vec3 = 4,
        EntityRef = 5,
    }

    internal readonly record struct PropertyEntry(
        string Name, PropertyKind Kind, bool BoolValue, long Int64Value, float FloatValue,
        string StringValue, Vec3 Vec3Value, uint LocalId);

    internal static PropertyEntry BoolEntry(string name, bool value) =>
        new(name, PropertyKind.Bool, value, 0, 0f, string.Empty, default, 0);

    internal static PropertyEntry IntEntry(string name, long value) =>
        new(name, PropertyKind.Int64, false, value, 0f, string.Empty, default, 0);

    internal static PropertyEntry FloatEntry(string name, float value) =>
        new(name, PropertyKind.Float, false, 0, value, string.Empty, default, 0);

    internal static PropertyEntry StringEntry(string name, string value) =>
        new(name, PropertyKind.String, false, 0, 0f, value, default, 0);

    internal static PropertyEntry Vec3Entry(string name, Vec3 value) =>
        new(name, PropertyKind.Vec3, false, 0, 0f, string.Empty, value, 0);

    internal static PropertyEntry EntityRefEntry(string name, EntityRef value) =>
        new(name, PropertyKind.EntityRef, false, 0, 0f, string.Empty, default, value.LocalId);

    public string Type { get; set; }
    internal List<PropertyEntry> Properties { get; } = new();

    public SceneComponentBuilder(string type)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(type);
        Type = type;
    }

    public SceneComponentBuilder Set(string name, bool value) =>
        Add(name, BoolEntry(name, value));

    public SceneComponentBuilder Set(string name, int value) =>
        Set(name, (long)value);

    public SceneComponentBuilder Set(string name, long value) =>
        Add(name, IntEntry(name, value));

    public SceneComponentBuilder Set(string name, float value) =>
        Add(name, FloatEntry(name, value));

    public SceneComponentBuilder Set(string name, string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        return Add(name, StringEntry(name, value));
    }

    public SceneComponentBuilder Set(string name, Vec3 value) =>
        Add(name, Vec3Entry(name, value));

    public SceneComponentBuilder Set(string name, SceneEntityBuilder value)
    {
        ArgumentNullException.ThrowIfNull(value);
        return Set(name, new EntityRef(value.LocalId));
    }

    public SceneComponentBuilder Set(string name, EntityRef value) =>
        Add(name, EntityRefEntry(name, value));

    private SceneComponentBuilder Add(string name, PropertyEntry entry)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        for (var i = 0; i < Properties.Count; i++)
        {
            if (Properties[i].Name == name)
            {
                Properties[i] = entry;
                return this;
            }
        }
        Properties.Add(entry);
        return this;
    }
}

public sealed class SceneEntityBuilder
{
    public string Id { get; set; } = string.Empty;
    public string SourcePath { get; set; } = string.Empty;
    // Unique within the owning SceneBuilder; assigned automatically by AddEntity when 0.
    public uint LocalId { get; set; }
    public uint ParentLocalId { get; set; }
    public Vec3 Position { get; set; }
    public Quat Rotation { get; set; } = Quat.Identity;
    public int Slot { get; set; } = -1;
    public bool HasCharacterExtension { get; set; }
    public bool VisualSuppressed { get; set; }
    public bool HasGraphics { get; set; }
    public string AnimationStateMachine { get; set; } = string.Empty;
    public string AnimationDef { get; set; } = string.Empty;
    public string OrientationNode { get; set; } = string.Empty;
    public string SequenceManagerResource { get; set; } = string.Empty;
    public string MaterialConfigResource { get; set; } = string.Empty;
    public SceneTransform Root { get; } = new();
    public List<SceneNodeBuilder> Nodes { get; } = new();
    public List<SceneMeshBuilder> Meshes { get; } = new();
    public List<SceneLightBuilder> Lights { get; } = new();
    public List<SceneColliderBuilder> Colliders { get; } = new();
    public List<SceneConstraintBuilder> Constraints { get; } = new();
    public List<SceneBoneBuilder> SkeletonBones { get; } = new();
    public List<SceneGraphicGroupBuilder> GraphicGroups { get; } = new();
    public List<SceneAnimationGroupBuilder> AnimationGroups { get; } = new();
    public List<SceneObjectAnimationBuilder> ObjectAnimations { get; } = new();
    public List<SceneComponentBuilder> Components { get; } = new();
    // Optional nested prefab reference. Instantiation expands the referenced prefab in place of
    // this entity (keeping this entity's transform and applying the overrides below).
    public string PrefabUri { get; set; } = string.Empty;
    internal List<SceneComponentBuilder.PropertyEntry> PrefabOverrides { get; } = new();

    public SceneEntityBuilder SetParent(SceneEntityBuilder parent)
    {
        ArgumentNullException.ThrowIfNull(parent);
        ParentLocalId = parent.LocalId;
        return this;
    }

    public SceneComponentBuilder AddComponent(string type)
    {
        var component = new SceneComponentBuilder(type);
        Components.Add(component);
        return component;
    }

    public SceneEntityBuilder SetPrefab(string prefabUri)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(prefabUri);
        PrefabUri = prefabUri;
        return this;
    }

    public SceneEntityBuilder Override(string name, bool value) =>
        AddOverride(name, SceneComponentBuilder.BoolEntry(name, value));

    public SceneEntityBuilder Override(string name, int value) =>
        Override(name, (long)value);

    public SceneEntityBuilder Override(string name, long value) =>
        AddOverride(name, SceneComponentBuilder.IntEntry(name, value));

    public SceneEntityBuilder Override(string name, float value) =>
        AddOverride(name, SceneComponentBuilder.FloatEntry(name, value));

    public SceneEntityBuilder Override(string name, string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        return AddOverride(name, SceneComponentBuilder.StringEntry(name, value));
    }

    public SceneEntityBuilder Override(string name, Vec3 value) =>
        AddOverride(name, SceneComponentBuilder.Vec3Entry(name, value));

    public SceneEntityBuilder Override(string name, SceneEntityBuilder value)
    {
        ArgumentNullException.ThrowIfNull(value);
        return Override(name, new EntityRef(value.LocalId));
    }

    public SceneEntityBuilder Override(string name, EntityRef value) =>
        AddOverride(name, SceneComponentBuilder.EntityRefEntry(name, value));

    public SceneEntityBuilder Override(string name, object? value)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        switch (value)
        {
        case bool b: return Override(name, b);
        case int i: return Override(name, (long)i);
        case long l: return Override(name, l);
        case short s: return Override(name, (long)s);
        case byte by: return Override(name, (long)by);
        case float f: return Override(name, f);
        case double d: return Override(name, (float)d);
        case string text: return Override(name, text);
        case Vec3 v: return Override(name, v);
        case SceneEntityBuilder entity: return Override(name, entity);
        case EntityRef entityRef: return Override(name, entityRef);
        default:
            throw new ArgumentException(
                $"Unsupported prefab override type '{value?.GetType().Name ?? "null"}'.",
                nameof(value));
        }
    }

    private SceneEntityBuilder AddOverride(string name, SceneComponentBuilder.PropertyEntry entry)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        for (var i = 0; i < PrefabOverrides.Count; i++)
        {
            if (PrefabOverrides[i].Name == name)
            {
                PrefabOverrides[i] = entry;
                return this;
            }
        }
        PrefabOverrides.Add(entry);
        return this;
    }

    internal EntityAdvancedSnapshot SnapshotAdvanced()
    {
        foreach (var value in new[]
                 {
                     Id, SourcePath, AnimationStateMachine, AnimationDef, OrientationNode,
                     SequenceManagerResource, MaterialConfigResource,
                 })
            ResourceWire.ValidateString(value);
        if (Constraints.Count > ResourceWire.MaxSceneConstraints)
            throw new InvalidOperationException("Scene entity has too many constraints.");
        if (SkeletonBones.Count > ResourceWire.MaxSceneBones)
            throw new InvalidOperationException("Scene entity has too many skeleton bones.");
        if (GraphicGroups.Count > ResourceWire.MaxSceneGroups ||
            AnimationGroups.Count > ResourceWire.MaxSceneGroups)
            throw new InvalidOperationException("Scene entity has too many groups.");
        if (ObjectAnimations.Count > ResourceWire.MaxSceneObjectAnimations)
            throw new InvalidOperationException("Scene entity has too many object animations.");
        if (Colliders.Count > ResourceWire.MaxSceneColliders)
            throw new InvalidOperationException("Scene entity has too many colliders.");

        var constraints = new ConstraintSnapshot[Constraints.Count];
        for (var i = 0; i < constraints.Length; i++)
        {
            var constraint = Constraints[i] ?? throw new InvalidOperationException(
                "Scene constraint must not be null.");
            constraints[i] = constraint.Snapshot();
        }
        var bones = new BoneSnapshot[SkeletonBones.Count];
        for (var i = 0; i < bones.Length; i++)
        {
            var bone = SkeletonBones[i] ?? throw new InvalidOperationException(
                "Scene skeleton bone must not be null.");
            bones[i] = bone.Snapshot(bones.Length);
        }
        var graphicGroups = new GraphicGroupSnapshot[GraphicGroups.Count];
        for (var i = 0; i < graphicGroups.Length; i++)
        {
            var group = GraphicGroups[i] ?? throw new InvalidOperationException(
                "Scene graphic group must not be null.");
            graphicGroups[i] = group.Snapshot();
        }
        var animationGroups = new AnimationGroupSnapshot[AnimationGroups.Count];
        for (var i = 0; i < animationGroups.Length; i++)
        {
            var group = AnimationGroups[i] ?? throw new InvalidOperationException(
                "Scene animation group must not be null.");
            animationGroups[i] = group.Snapshot();
        }
        var animations = new ObjectAnimationSnapshot[ObjectAnimations.Count];
        for (var i = 0; i < animations.Length; i++)
        {
            var animation = ObjectAnimations[i] ?? throw new InvalidOperationException(
                "Scene object animation must not be null.");
            animations[i] = animation.Snapshot();
        }
        var colliders = new ColliderSnapshot[Colliders.Count];
        for (var i = 0; i < colliders.Length; i++)
        {
            var collider = Colliders[i] ?? throw new InvalidOperationException(
                "Scene collider must not be null.");
            colliders[i] = collider.Snapshot();
        }
        var skins = new SkinSnapshot[Meshes.Count];
        for (var i = 0; i < skins.Length; i++)
        {
            var mesh = Meshes[i] ?? throw new InvalidOperationException(
                "Scene mesh must not be null.");
            skins[i] = mesh.Skin is null ? SceneSkinningBuilder.EmptySnapshot : mesh.Skin.Snapshot();
        }
        return new EntityAdvancedSnapshot(
            AnimationStateMachine ?? string.Empty,
            AnimationDef ?? string.Empty,
            OrientationNode ?? string.Empty,
            SequenceManagerResource ?? string.Empty,
            MaterialConfigResource ?? string.Empty,
            constraints,
            bones,
            graphicGroups,
            animationGroups,
            animations,
            colliders,
            skins);
    }
}

// Builds a neutral core::SceneAsset (entities/nodes/meshes/materials/lights/colliders/
// constraints/skeleton/group/object-animation/skinning descriptors).
public sealed class SceneBuilder
{
    private uint _nextLocalId = 1;

    public SceneAssetKind Kind { get; set; } = SceneAssetKind.Scene;
    public string SourcePath { get; set; } = string.Empty;
    public string Title { get; set; } = string.Empty;
    public string Group { get; set; } = string.Empty;
    public List<MaterialBuilder> Materials { get; } = new();
    public List<SceneMaterialGroupBuilder> MaterialGroups { get; } = new();
    public List<SceneEntityBuilder> Entities { get; } = new();

    public MaterialBuilder AddMaterial(string name)
    {
        var material = new MaterialBuilder(name);
        Materials.Add(material);
        return material;
    }

    public SceneEntityBuilder AddEntity(string id)
    {
        var entity = new SceneEntityBuilder { Id = id, LocalId = _nextLocalId++ };
        Entities.Add(entity);
        return entity;
    }

    private static void WriteTransform(BinaryWriter writer, SceneTransform transform)
    {
        WriteVec3(writer, transform.Position);
        WriteQuat(writer, transform.Rotation);
        WriteVec3(writer, transform.Scale);
    }

    private static void WriteVec3(BinaryWriter writer, Vec3 value)
    {
        ResourceWire.RequireFinite(value.X, nameof(value.X));
        ResourceWire.RequireFinite(value.Y, nameof(value.Y));
        ResourceWire.RequireFinite(value.Z, nameof(value.Z));
        writer.Write(value.X);
        writer.Write(value.Y);
        writer.Write(value.Z);
    }

    private static void WriteQuat(BinaryWriter writer, Quat value)
    {
        ResourceWire.RequireFinite(value.X, nameof(value.X));
        ResourceWire.RequireFinite(value.Y, nameof(value.Y));
        ResourceWire.RequireFinite(value.Z, nameof(value.Z));
        ResourceWire.RequireFinite(value.W, nameof(value.W));
        writer.Write(value.X);
        writer.Write(value.Y);
        writer.Write(value.Z);
        writer.Write(value.W);
    }

    private static void WriteTrack(BinaryWriter writer, TrackSnapshot track)
    {
        writer.Write(track.BoneNameHash);
        writer.Write((uint)track.PositionKeys.Length);
        foreach (var key in track.PositionKeys)
        {
            writer.Write(key.Time);
            writer.Write(key.X);
            writer.Write(key.Y);
            writer.Write(key.Z);
        }
        writer.Write((uint)track.RotationKeys.Length);
        foreach (var key in track.RotationKeys)
        {
            writer.Write(key.Time);
            writer.Write(key.X);
            writer.Write(key.Y);
            writer.Write(key.Z);
            writer.Write(key.W);
        }
        writer.Write((uint)track.ScaleKeys.Length);
        foreach (var key in track.ScaleKeys)
        {
            writer.Write(key.Time);
            writer.Write(key.X);
            writer.Write(key.Y);
            writer.Write(key.Z);
        }
        ResourceWire.WriteString(writer, track.TargetName);
        writer.Write((byte)track.Interpolation);
        writer.Write(track.StartTime);
        writer.Write(track.Duration);
        writer.Write((byte)(track.Loop ? 1 : 0));
        writer.Write((byte)(track.Enabled ? 1 : 0));
    }

    private static void WriteSkin(BinaryWriter writer, SkinSnapshot skin)
    {
        writer.Write((byte)(skin.Active ? 1 : 0));
        ResourceWire.WriteString(writer, skin.RootBoneNode);
        writer.Write((uint)skin.BoneNodes.Length);
        foreach (var boneNode in skin.BoneNodes)
            ResourceWire.WriteString(writer, boneNode);
        writer.Write((uint)skin.InverseBindPoses.Length);
        foreach (var pose in skin.InverseBindPoses)
            foreach (var value in pose)
                writer.Write(value);
        foreach (var value in skin.GlobalSkinTransform)
            writer.Write(value);
        writer.Write((uint)skin.BoneMappings.Length);
        foreach (var mapping in skin.BoneMappings)
        {
            writer.Write((uint)mapping.Length);
            foreach (var bone in mapping)
                writer.Write(bone);
        }
        writer.Write(skin.SkinBlend);
    }

    private static void WriteProperty(BinaryWriter writer, SceneComponentBuilder.PropertyEntry property)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(property.Name);
        ResourceWire.ValidateString(property.Name);
        ResourceWire.WriteString(writer, property.Name);
        writer.Write((byte)property.Kind);
        switch (property.Kind)
        {
        case SceneComponentBuilder.PropertyKind.Bool:
            writer.Write((byte)(property.BoolValue ? 1 : 0));
            break;
        case SceneComponentBuilder.PropertyKind.Int64:
            writer.Write(property.Int64Value);
            break;
        case SceneComponentBuilder.PropertyKind.Float:
            ResourceWire.RequireFinite(property.FloatValue, property.Name);
            writer.Write(property.FloatValue);
            break;
        case SceneComponentBuilder.PropertyKind.String:
            ResourceWire.ValidateString(property.StringValue);
            ResourceWire.WriteString(writer, property.StringValue);
            break;
        case SceneComponentBuilder.PropertyKind.Vec3:
            WriteVec3(writer, property.Vec3Value);
            break;
        case SceneComponentBuilder.PropertyKind.EntityRef:
            writer.Write(property.LocalId);
            break;
        default:
            throw new InvalidOperationException("Unknown scene component property kind.");
        }
    }

    private static void ValidateProperty(SceneComponentBuilder.PropertyEntry property)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(property.Name);
        ResourceWire.ValidateString(property.Name);
        if (property.Kind == SceneComponentBuilder.PropertyKind.Float)
            ResourceWire.RequireFinite(property.FloatValue, property.Name);
        else if (property.Kind == SceneComponentBuilder.PropertyKind.Vec3)
            ResourceWire.RequireFinite(property.Vec3Value, property.Name);
        else if (property.Kind == SceneComponentBuilder.PropertyKind.String)
            ResourceWire.ValidateString(property.StringValue);
    }

    private static void WriteEntity(BinaryWriter writer, SceneEntityBuilder entity,
                                    EntityAdvancedSnapshot advanced)
    {
        ResourceWire.ValidateString(entity.Id);
        ResourceWire.ValidateString(entity.SourcePath);
        ResourceWire.WriteString(writer, entity.Id);
        ResourceWire.WriteString(writer, entity.SourcePath);
        WriteVec3(writer, entity.Position);
        WriteQuat(writer, entity.Rotation);
        writer.Write(entity.Slot);
        writer.Write((byte)(entity.HasCharacterExtension ? 1 : 0));
        writer.Write((byte)(entity.VisualSuppressed ? 1 : 0));
        writer.Write((byte)(entity.HasGraphics ? 1 : 0));
        ResourceWire.WriteString(writer, advanced.AnimationStateMachine);
        ResourceWire.WriteString(writer, advanced.AnimationDef);
        ResourceWire.WriteString(writer, advanced.OrientationNode);
        ResourceWire.WriteString(writer, advanced.SequenceManagerResource);
        ResourceWire.WriteString(writer, advanced.MaterialConfigResource);
        WriteTransform(writer, entity.Root);

        if (entity.Nodes.Count > ResourceWire.MaxSceneNodes)
            throw new InvalidOperationException("Scene entity has too many nodes.");
        writer.Write((uint)entity.Nodes.Count);
        for (var i = 0; i < entity.Nodes.Count; i++)
        {
            var node = entity.Nodes[i] ?? throw new InvalidOperationException(
                "Scene node must not be null.");
            ResourceWire.ValidateString(node.Name);
            if (node.ParentIndex < -1 || node.ParentIndex >= entity.Nodes.Count)
                throw new InvalidOperationException("Scene node parent index is out of range.");
            ResourceWire.WriteString(writer, node.Name);
            writer.Write(node.ParentIndex);
            WriteTransform(writer, node.Local);
            writer.Write((byte)(node.Visible ? 1 : 0));
            writer.Write((byte)(node.ShadowCaster ? 1 : 0));
            writer.Write(node.LodGroup);
            writer.Write(node.LodIndex);
            ResourceWire.RequireFinite(node.MaxDistance, nameof(node.MaxDistance));
            writer.Write(node.MaxDistance);
        }

        if (entity.Meshes.Count > ResourceWire.MaxSceneMeshes)
            throw new InvalidOperationException("Scene entity has too many meshes.");
        if (advanced.MeshSkins.Length != entity.Meshes.Count)
            throw new InvalidOperationException("Scene mesh skin snapshot is out of sync.");
        writer.Write((uint)entity.Meshes.Count);
        for (var mi = 0; mi < entity.Meshes.Count; mi++)
        {
            var mesh = entity.Meshes[mi];
            ResourceWire.ValidateString(mesh.Node);
            ResourceWire.ValidateString(mesh.Resource);
            ResourceWire.WriteString(writer, mesh.Node);
            ResourceWire.WriteString(writer, mesh.Resource);
            writer.Write(mesh.SectionIndex);
            ModelBuilder.GeometrySnapshot? meshGeometry = null;
            if (mesh.Geometry is null)
            {
                writer.Write((byte)0);
            }
            else
            {
                meshGeometry = mesh.Geometry.SnapshotGeometry();
                writer.Write((byte)1);
                ModelBuilder.WriteGeometryBody(writer, meshGeometry.Value);
            }
            WriteTransform(writer, mesh.Local);
            writer.Write((byte)(mesh.Enabled ? 1 : 0));
            writer.Write((byte)(mesh.LinkNode ? 1 : 0));
            writer.Write((byte)(mesh.ShadowCaster ? 1 : 0));
            writer.Write(mesh.LodGroup);
            writer.Write(mesh.LodIndex);
            ResourceWire.RequireFinite(mesh.MaxDistance, nameof(mesh.MaxDistance));
            writer.Write(mesh.MaxDistance);
            if (mesh.AtomMaterials.Count > ResourceWire.MaxSceneMaterials)
                throw new InvalidOperationException("Scene mesh has too many atom materials.");
            writer.Write((uint)mesh.AtomMaterials.Count);
            foreach (var material in mesh.AtomMaterials)
            {
                ArgumentNullException.ThrowIfNull(material);
                material.WriteBody(writer);
            }
            if (mesh.AtomMaterialResources.Count > ResourceWire.MaxSceneMaterials)
                throw new InvalidOperationException("Scene mesh has too many material resources.");
            writer.Write((uint)mesh.AtomMaterialResources.Count);
            foreach (var resource in mesh.AtomMaterialResources)
            {
                ResourceWire.ValidateString(resource);
                ResourceWire.WriteString(writer, resource);
            }
            var materialSlots = Math.Max(mesh.AtomMaterials.Count, mesh.AtomMaterialResources.Count);
            ResourceWire.ValidateRenderAtoms(mesh.RenderAtoms, materialSlots, meshGeometry);
            WriteSkin(writer, advanced.MeshSkins[mi]);
            if (mesh.RenderAtoms.Count > 0)
            {
                writer.Write(ResourceWire.RenderAtomsTag);
                writer.Write((uint)mesh.RenderAtoms.Count);
                foreach (var atom in mesh.RenderAtoms)
                {
                    writer.Write(atom.BaseVertex);
                    writer.Write(atom.TriangleCount);
                    writer.Write(atom.BaseIndex);
                    writer.Write(atom.GeometrySliceLength);
                    writer.Write(atom.MaterialId);
                }
            }
        }

        if (entity.Lights.Count > ResourceWire.MaxSceneLights)
            throw new InvalidOperationException("Scene entity has too many lights.");
        writer.Write((uint)entity.Lights.Count);
        foreach (var light in entity.Lights)
        {
            ResourceWire.ValidateString(light.Node);
            ResourceWire.WriteString(writer, light.Node);
            writer.Write((int)light.Kind);
            writer.Write((byte)(light.Enabled ? 1 : 0));
            WriteVec3(writer, light.Color);
            ResourceWire.RequireFinite(light.Multiplier, nameof(light.Multiplier));
            ResourceWire.RequireFinite(light.NearRange, nameof(light.NearRange));
            ResourceWire.RequireFinite(light.FarRange, nameof(light.FarRange));
            ResourceWire.RequireFinite(light.SpotAngleStartDeg, nameof(light.SpotAngleStartDeg));
            ResourceWire.RequireFinite(light.SpotAngleEndDeg, nameof(light.SpotAngleEndDeg));
            writer.Write(light.Multiplier);
            writer.Write(light.NearRange);
            writer.Write(light.FarRange);
            writer.Write(light.SpotAngleStartDeg);
            writer.Write(light.SpotAngleEndDeg);
            writer.Write((byte)(light.Specular ? 1 : 0));
            writer.Write((byte)(light.ShadowCaster ? 1 : 0));
        }

        if (entity.Colliders.Count > ResourceWire.MaxSceneColliders)
            throw new InvalidOperationException("Scene entity has too many colliders.");
        if (advanced.Colliders.Length != entity.Colliders.Count)
            throw new InvalidOperationException("Scene collider snapshot is out of sync.");
        writer.Write((uint)entity.Colliders.Count);
        foreach (var collider in advanced.Colliders)
        {
            ResourceWire.WriteString(writer, collider.Name);
            ResourceWire.WriteString(writer, collider.AttachNode);
            writer.Write((byte)(collider.HasAttachNode ? 1 : 0));
            ResourceWire.WriteString(writer, collider.TemplateName);
            ResourceWire.WriteString(writer, collider.CollisionClass);
            writer.Write(collider.CollisionGroup);
            writer.Write(collider.CollidesWithMask);
            writer.Write((byte)(collider.HasCollisionGroups ? 1 : 0));
            writer.Write((byte)(collider.Enabled ? 1 : 0));
            writer.Write((byte)(collider.Dynamic ? 1 : 0));
            writer.Write((byte)(collider.NoCollision ? 1 : 0));
            writer.Write((byte)(collider.Keyframed ? 1 : 0));
            writer.Write((byte)(collider.EditorOnly ? 1 : 0));
            writer.Write((byte)(collider.CollidesWithMover ? 1 : 0));
            writer.Write((uint)collider.RayTypes.Length);
            foreach (var rayType in collider.RayTypes) writer.Write(rayType);
            writer.Write((uint)collider.RemovedRayTypes.Length);
            foreach (var rayType in collider.RemovedRayTypes) writer.Write(rayType);
            writer.Write(collider.Friction);
            writer.Write(collider.Restitution);
            writer.Write(collider.LinearDamping);
            writer.Write(collider.AngularDamping);
            writer.Write((byte)(collider.GivesStandingVelocity ? 1 : 0));
            writer.Write((byte)(collider.TakesMoverForce ? 1 : 0));
            writer.Write((byte)(collider.Sweep ? 1 : 0));
            writer.Write((byte)(collider.TwoSided ? 1 : 0));
            writer.Write((byte)(collider.CollidesWithWheels ? 1 : 0));
            writer.Write((byte)(collider.GetStandingWeight ? 1 : 0));
            writer.Write((byte)(collider.MinorBody ? 1 : 0));
            writer.Write((byte)(collider.Findable ? 1 : 0));
            writer.Write((byte)(collider.Editable ? 1 : 0));
            writer.Write((byte)(collider.CollidesWithCloth ? 1 : 0));
            writer.Write((byte)(collider.Hardware ? 1 : 0));
            writer.Write((byte)(collider.Synchronized ? 1 : 0));
            writer.Write(collider.CollisionScriptFilter);
            writer.Write(collider.CollisionScriptQuietTime);
            writer.Write(collider.WindCoefficient);
            writer.Write(collider.WaterDensity);
            if (collider.IsTrigger)
                writer.Write(ResourceWire.ColliderTriggerTag);
            writer.Write((uint)collider.Shapes.Length);
            foreach (var shape in collider.Shapes)
            {
                writer.Write((int)shape.Shape);
                ResourceWire.WriteString(writer, shape.GeometryNode);
                WriteVec3(writer, shape.Center);
                WriteVec3(writer, shape.HalfExtents);
                writer.Write(shape.Radius);
                writer.Write(shape.HalfHeight);
                WriteQuat(writer, shape.Rotation);
                WriteVec3(writer, shape.GeometryScale);
                writer.Write(shape.Mass);
                if (shape.Geometry is { } shapeGeometry)
                {
                    writer.Write(ResourceWire.ColliderGeometryTag);
                    ModelBuilder.WriteGeometryBody(writer, shapeGeometry);
                }
            }
        }

        writer.Write((uint)advanced.Constraints.Length);
        foreach (var constraint in advanced.Constraints)
        {
            ResourceWire.WriteString(writer, constraint.Name);
            ResourceWire.WriteString(writer, constraint.Type);
            ResourceWire.WriteString(writer, constraint.BodyA);
            ResourceWire.WriteString(writer, constraint.BodyB);
            ResourceWire.WriteString(writer, constraint.PivotNode);
            ResourceWire.WriteString(writer, constraint.TwistAxisNode);
            writer.Write(constraint.TwistAxisKind);
            ResourceWire.WriteString(writer, constraint.PlaneAxisNode);
            writer.Write(constraint.PlaneAxisKind);
            writer.Write(constraint.TwistMin);
            writer.Write(constraint.TwistMax);
            writer.Write(constraint.ConeY);
            writer.Write(constraint.ConeZ);
            writer.Write(constraint.MinAngle);
            writer.Write(constraint.MaxAngle);
            writer.Write(constraint.MinRestitution);
            writer.Write(constraint.MaxRestitution);
            writer.Write(constraint.Damping);
            writer.Write(constraint.SpringConstant);
            writer.Write(constraint.TwistFreedom);
            writer.Write(constraint.ConeFreedom);
            writer.Write(constraint.Projection);
            writer.Write((byte)(constraint.Enabled ? 1 : 0));
        }

        writer.Write((uint)advanced.SkeletonBones.Length);
        foreach (var bone in advanced.SkeletonBones)
        {
            ResourceWire.WriteString(writer, bone.Name);
            writer.Write(bone.ParentIndex);
            foreach (var value in bone.LocalTransform)
                writer.Write(value);
        }

        writer.Write((uint)advanced.GraphicGroups.Length);
        foreach (var group in advanced.GraphicGroups)
        {
            ResourceWire.WriteString(writer, group.Name);
            writer.Write((byte)(group.Enabled ? 1 : 0));
            writer.Write((uint)group.Nodes.Length);
            foreach (var node in group.Nodes)
                ResourceWire.WriteString(writer, node);
        }

        writer.Write((uint)advanced.AnimationGroups.Length);
        foreach (var group in advanced.AnimationGroups)
        {
            ResourceWire.WriteString(writer, group.Name);
            writer.Write((uint)group.Nodes.Length);
            foreach (var node in group.Nodes)
                ResourceWire.WriteString(writer, node);
        }

        writer.Write((uint)advanced.ObjectAnimations.Length);
        foreach (var animation in advanced.ObjectAnimations)
        {
            ResourceWire.WriteString(writer, animation.Node);
            WriteTrack(writer, animation.Position);
            WriteTrack(writer, animation.Rotation);
        }

        // Optional trailing extension: localId/parentLocalId/component descriptors.
        // Older payloads without it keep localId = 0 and no components.
        if (entity.LocalId != 0 || entity.ParentLocalId != 0 || entity.Components.Count != 0 ||
            !string.IsNullOrEmpty(entity.PrefabUri) || entity.PrefabOverrides.Count != 0)
        {
            if (entity.Components.Count > ResourceWire.MaxSceneComponents)
                throw new InvalidOperationException("Scene entity has too many components.");
            writer.Write(ResourceWire.EntityExtensionTag);
            writer.Write(entity.LocalId);
            writer.Write(entity.ParentLocalId);
            writer.Write((uint)entity.Components.Count);
            foreach (var component in entity.Components)
            {
                ArgumentNullException.ThrowIfNull(component);
                ResourceWire.ValidateString(component.Type);
                if (string.IsNullOrWhiteSpace(component.Type))
                    throw new InvalidOperationException("Scene component type must not be empty.");
                if (component.Properties.Count > ResourceWire.MaxSceneComponentProperties)
                    throw new InvalidOperationException("Scene component has too many properties.");
                ResourceWire.WriteString(writer, component.Type);
                writer.Write((uint)component.Properties.Count);
                foreach (var property in component.Properties)
                    WriteProperty(writer, property);
            }
        }

        // Optional nested-prefab extension (ENX2), kept separate so old payloads stay valid.
        if (!string.IsNullOrEmpty(entity.PrefabUri) || entity.PrefabOverrides.Count != 0)
        {
            ResourceWire.ValidateString(entity.PrefabUri);
            if (entity.PrefabOverrides.Count > ResourceWire.MaxSceneComponentProperties)
                throw new InvalidOperationException("Scene entity has too many prefab overrides.");
            writer.Write(ResourceWire.EntityPrefabExtensionTag);
            ResourceWire.WriteString(writer, entity.PrefabUri ?? string.Empty);
            writer.Write((uint)entity.PrefabOverrides.Count);
            foreach (var property in entity.PrefabOverrides)
                WriteProperty(writer, property);
        }
    }

    private void NormalizeLocalIds()
    {
        var used = new HashSet<uint>();
        foreach (var entity in Entities)
        {
            ArgumentNullException.ThrowIfNull(entity);
            if (entity.LocalId != 0 && !used.Add(entity.LocalId))
                throw new InvalidOperationException(
                    $"Scene entity localId {entity.LocalId} is duplicated.");
        }
        var next = _nextLocalId;
        foreach (var entity in Entities)
        {
            if (entity.LocalId != 0) continue;
            while (!used.Add(next)) next++;
            entity.LocalId = next++;
        }
        if (next > _nextLocalId) _nextLocalId = next;
    }

    public BuiltResource Build()
    {
        ResourceWire.ValidateString(SourcePath);
        ResourceWire.ValidateString(Title);
        ResourceWire.ValidateString(Group);
        if (!Enum.IsDefined(Kind))
            throw new InvalidOperationException("Unknown scene asset kind.");
        if (Materials.Count > ResourceWire.MaxSceneMaterials)
            throw new InvalidOperationException("Scene has too many materials.");
        foreach (var material in Materials)
        {
            ArgumentNullException.ThrowIfNull(material);
            material.Validate();
        }
        if (MaterialGroups.Count > ResourceWire.MaxSceneMaterials)
            throw new InvalidOperationException("Scene has too many material groups.");
        foreach (var group in MaterialGroups)
        {
            ArgumentNullException.ThrowIfNull(group);
            ResourceWire.ValidateString(group.Name);
            if (group.Nodes.Count > ResourceWire.MaxSceneNodes)
                throw new InvalidOperationException("Scene material group has too many nodes.");
            foreach (var node in group.Nodes)
                ResourceWire.ValidateString(node);
        }
        if (Entities.Count > ResourceWire.MaxSceneEntities)
            throw new InvalidOperationException("Scene has too many entities.");
        NormalizeLocalIds();
        foreach (var entity in Entities)
        {
            ResourceWire.ValidateString(entity.PrefabUri);
            if (entity.PrefabOverrides.Count > ResourceWire.MaxSceneComponentProperties)
                throw new InvalidOperationException("Scene entity has too many prefab overrides.");
            foreach (var property in entity.PrefabOverrides)
                ValidateProperty(property);
            foreach (var component in entity.Components)
            {
                ArgumentNullException.ThrowIfNull(component);
                ResourceWire.ValidateString(component.Type);
                if (string.IsNullOrWhiteSpace(component.Type))
                    throw new InvalidOperationException("Scene component type must not be empty.");
                if (component.Properties.Count > ResourceWire.MaxSceneComponentProperties)
                    throw new InvalidOperationException("Scene component has too many properties.");
                foreach (var property in component.Properties)
                    ValidateProperty(property);
            }
        }
        var snapshots = new EntityAdvancedSnapshot[Entities.Count];
        for (var i = 0; i < snapshots.Length; i++)
        {
            ArgumentNullException.ThrowIfNull(Entities[i]);
            snapshots[i] = Entities[i].SnapshotAdvanced();
        }
        var resourceType = Kind == SceneAssetKind.Prefab ? ResourceType.Prefab : ResourceType.Scene;
        return ResourceWire.Serialize(resourceType, writer =>
        {
            writer.Write((byte)Kind);
            ResourceWire.WriteString(writer, SourcePath);
            writer.Write((uint)Materials.Count);
            foreach (var material in Materials)
                material.WriteBody(writer);
            writer.Write((uint)MaterialGroups.Count);
            foreach (var group in MaterialGroups)
            {
                ResourceWire.WriteString(writer, group.Name);
                writer.Write((byte)(group.Enabled ? 1 : 0));
                writer.Write((uint)group.Nodes.Count);
                foreach (var node in group.Nodes)
                    ResourceWire.WriteString(writer, node);
            }
            writer.Write((uint)Entities.Count);
            for (var i = 0; i < Entities.Count; i++)
                WriteEntity(writer, Entities[i], snapshots[i]);
            if (!string.IsNullOrEmpty(Title) || !string.IsNullOrEmpty(Group))
            {
                writer.Write(ResourceWire.SceneAssetMetaTag);
                ResourceWire.WriteString(writer, Title ?? string.Empty);
                ResourceWire.WriteString(writer, Group ?? string.Empty);
            }
        });
    }
}

// Builds a reusable prefab asset (ResourceType.Prefab). The prefab has one root entity and
// any number of child entities; nested prefabs are attached with SceneEntityBuilder.SetPrefab.
public sealed class PrefabBuilder
{
    private readonly SceneBuilder _scene = new() { Kind = SceneAssetKind.Prefab };

    public PrefabBuilder()
    {
        Root = _scene.AddEntity("root");
    }

    public string Title
    {
        get => _scene.Title;
        set => _scene.Title = value ?? string.Empty;
    }

    public string Group
    {
        get => _scene.Group;
        set => _scene.Group = value ?? string.Empty;
    }

    public string SourcePath
    {
        get => _scene.SourcePath;
        set => _scene.SourcePath = value ?? string.Empty;
    }

    public SceneEntityBuilder Root { get; }
    public SceneEntityBuilder RootEntity => Root;
    public List<SceneEntityBuilder> Children { get; } = new();
    public List<SceneEntityBuilder> Entities => _scene.Entities;
    public List<MaterialBuilder> Materials => _scene.Materials;
    public List<SceneMaterialGroupBuilder> MaterialGroups => _scene.MaterialGroups;

    public SceneEntityBuilder AddChild(string id)
    {
        var child = _scene.AddEntity(id);
        child.SetParent(Root);
        Children.Add(child);
        return child;
    }

    public SceneEntityBuilder AddChild(SceneEntityBuilder parent, string id)
    {
        ArgumentNullException.ThrowIfNull(parent);
        var child = _scene.AddEntity(id);
        child.SetParent(parent);
        Children.Add(child);
        return child;
    }

    public SceneEntityBuilder AddEntity(string id) => AddChild(id);

    public SceneComponentBuilder AddComponent(string type) => Root.AddComponent(type);

    public MaterialBuilder AddMaterial(string name) => _scene.AddMaterial(name);

    public BuiltResource Build()
    {
        foreach (var child in Children)
        {
            ArgumentNullException.ThrowIfNull(child);
            if (!_scene.Entities.Contains(child))
                _scene.Entities.Add(child);
            if (child.ParentLocalId == 0)
                child.ParentLocalId = Root.LocalId;
        }
        _scene.Kind = SceneAssetKind.Prefab;
        return _scene.Build();
    }
}

internal readonly record struct TranslationKeySnapshot(float Time, float X, float Y, float Z);
internal readonly record struct RotationKeySnapshot(float Time, float X, float Y, float Z, float W);
internal readonly record struct ScaleKeySnapshot(float Time, float X, float Y, float Z);

internal readonly record struct TrackSnapshot(
    ulong BoneNameHash,
    TranslationKeySnapshot[] PositionKeys,
    RotationKeySnapshot[] RotationKeys,
    ScaleKeySnapshot[] ScaleKeys,
    string TargetName,
    AnimationInterpolation Interpolation,
    float StartTime,
    float Duration,
    bool Loop,
    bool Enabled);

internal readonly record struct ObjectAnimationSnapshot(
    string Node, TrackSnapshot Position, TrackSnapshot Rotation);

internal readonly record struct BoneSnapshot(string Name, int ParentIndex, float[] LocalTransform);

internal readonly record struct GraphicGroupSnapshot(string Name, bool Enabled, string[] Nodes);

internal readonly record struct AnimationGroupSnapshot(string Name, string[] Nodes);

internal readonly record struct SkinSnapshot(
    bool Active,
    string RootBoneNode,
    string[] BoneNodes,
    float[][] InverseBindPoses,
    float[] GlobalSkinTransform,
    uint[][] BoneMappings,
    float SkinBlend);

internal readonly record struct ConstraintSnapshot(
    string Name,
    string Type,
    string BodyA,
    string BodyB,
    string PivotNode,
    string TwistAxisNode,
    byte TwistAxisKind,
    string PlaneAxisNode,
    byte PlaneAxisKind,
    float TwistMin,
    float TwistMax,
    float ConeY,
    float ConeZ,
    float MinAngle,
    float MaxAngle,
    float MinRestitution,
    float MaxRestitution,
    float Damping,
    float SpringConstant,
    float TwistFreedom,
    float ConeFreedom,
    float Projection,
    bool Enabled);

internal readonly record struct ColliderShapeSnapshot(
    SceneColliderShape Shape,
    string GeometryNode,
    Vec3 Center,
    Vec3 HalfExtents,
    float Radius,
    float HalfHeight,
    Quat Rotation,
    Vec3 GeometryScale,
    float Mass,
    ModelBuilder.GeometrySnapshot? Geometry);

internal readonly record struct ColliderSnapshot(
    string Name,
    string AttachNode,
    bool HasAttachNode,
    string TemplateName,
    string CollisionClass,
    int CollisionGroup,
    uint CollidesWithMask,
    bool HasCollisionGroups,
    bool Enabled,
    bool Dynamic,
    bool NoCollision,
    bool Keyframed,
    bool EditorOnly,
    bool IsTrigger,
    bool CollidesWithMover,
    ulong[] RayTypes,
    ulong[] RemovedRayTypes,
    float Friction,
    float Restitution,
    float LinearDamping,
    float AngularDamping,
    bool GivesStandingVelocity,
    bool TakesMoverForce,
    bool Sweep,
    bool TwoSided,
    bool CollidesWithWheels,
    bool GetStandingWeight,
    bool MinorBody,
    bool Findable,
    bool Editable,
    bool CollidesWithCloth,
    bool Hardware,
    bool Synchronized,
    int CollisionScriptFilter,
    float CollisionScriptQuietTime,
    float WindCoefficient,
    float WaterDensity,
    ColliderShapeSnapshot[] Shapes);

internal sealed class EntityAdvancedSnapshot
{
    public EntityAdvancedSnapshot(
        string animationStateMachine,
        string animationDef,
        string orientationNode,
        string sequenceManagerResource,
        string materialConfigResource,
        ConstraintSnapshot[] constraints,
        BoneSnapshot[] skeletonBones,
        GraphicGroupSnapshot[] graphicGroups,
        AnimationGroupSnapshot[] animationGroups,
        ObjectAnimationSnapshot[] objectAnimations,
        ColliderSnapshot[] colliders,
        SkinSnapshot[] meshSkins)
    {
        AnimationStateMachine = animationStateMachine;
        AnimationDef = animationDef;
        OrientationNode = orientationNode;
        SequenceManagerResource = sequenceManagerResource;
        MaterialConfigResource = materialConfigResource;
        Constraints = constraints;
        SkeletonBones = skeletonBones;
        GraphicGroups = graphicGroups;
        AnimationGroups = animationGroups;
        ObjectAnimations = objectAnimations;
        Colliders = colliders;
        MeshSkins = meshSkins;
    }

    public string AnimationStateMachine { get; }
    public string AnimationDef { get; }
    public string OrientationNode { get; }
    public string SequenceManagerResource { get; }
    public string MaterialConfigResource { get; }
    public ConstraintSnapshot[] Constraints { get; }
    public BoneSnapshot[] SkeletonBones { get; }
    public GraphicGroupSnapshot[] GraphicGroups { get; }
    public AnimationGroupSnapshot[] AnimationGroups { get; }
    public ObjectAnimationSnapshot[] ObjectAnimations { get; }
    public ColliderSnapshot[] Colliders { get; }
    public SkinSnapshot[] MeshSkins { get; }
}

internal static class ResourceWire
{
    public const int MaxStringBytes = 4096;
    public const int MaxPayloadBytes = 64 * 1024 * 1024;
    public const int MaxMaterialTextures = 256;
    public const int MaxSceneEntities = 4096;
    public const int MaxSceneNodes = 8192;
    public const int MaxSceneMeshes = 8192;
    public const int MaxSceneMaterials = 4096;
    public const int MaxSceneLights = 4096;
    public const int MaxSceneColliders = 4096;
    public const int MaxSceneRayTypes = 256;
    public const int MaxSceneShapes = 256;
    public const int MaxSceneConstraints = 4096;
    public const int MaxSceneBones = 8192;
    public const int MaxSceneGroups = 4096;
    public const int MaxSceneGroupNodes = 8192;
    public const int MaxSceneObjectAnimations = 8192;
    public const int MaxSceneAnimationKeys = 65536;
    public const int MaxSceneSkinBones = 8192;
    public const int MaxSceneSkinMappings = 4096;
    public const int MaxSceneSkinMappingBones = 8192;
    public const int MaxSceneComponents = 4096;
    public const int MaxSceneComponentProperties = 4096;

    internal static readonly byte[] Magic = { (byte)'P', (byte)'B', (byte)'R', (byte)'1' };
    internal static readonly byte[] GeometryExtensionTag = { (byte)'G', (byte)'E', (byte)'X', (byte)'1' };
    internal static readonly byte[] GeometryExtensionTag2 = { (byte)'G', (byte)'E', (byte)'X', (byte)'2' };
    internal static readonly byte[] RenderAtomsTag = { (byte)'R', (byte)'A', (byte)'T', (byte)'1' };
    internal static readonly byte[] ColliderGeometryTag = { (byte)'C', (byte)'G', (byte)'E', (byte)'1' };
    internal static readonly byte[] ColliderTriggerTag = { (byte)'T', (byte)'R', (byte)'G', (byte)'1' };
    internal static readonly byte[] EntityExtensionTag = { (byte)'E', (byte)'N', (byte)'X', (byte)'1' };
    internal static readonly byte[] EntityPrefabExtensionTag = { (byte)'E', (byte)'N', (byte)'X', (byte)'2' };
    internal static readonly byte[] SceneAssetMetaTag = { (byte)'S', (byte)'A', (byte)'M', (byte)'1' };

    internal static void ValidateRenderAtoms(IReadOnlyList<SceneRenderAtom> atoms, int materialSlots,
                                             ModelBuilder.GeometrySnapshot? geometry)
    {
        if (atoms.Count > MaxSceneMaterials)
            throw new InvalidOperationException("Scene mesh has too many render atoms.");
        if (materialSlots > 0 && atoms.Count > materialSlots)
            throw new InvalidOperationException(
                "Scene mesh render atom count must not exceed its material slot count.");
        foreach (var atom in atoms)
        {
            if (atom.TriangleCount == 0 || atom.TriangleCount > (uint)ModelBuilder.MaxTriangles)
                throw new InvalidOperationException("Scene mesh render atom triangle count is out of range.");
            if (atom.BaseIndex % 3 != 0)
                throw new InvalidOperationException(
                    "Scene mesh render atom base index must be triangle-aligned.");
            if (geometry is { } g)
            {
                var vertexCount = (uint)g.Positions.Length;
                var indexCount = (ulong)g.TriangleCount * 3;
                if (atom.BaseVertex >= vertexCount)
                    throw new InvalidOperationException(
                        "Scene mesh render atom base vertex is out of range.");
                if (atom.GeometrySliceLength > vertexCount ||
                    (atom.GeometrySliceLength > 0 &&
                     (ulong)atom.BaseVertex + atom.GeometrySliceLength > vertexCount))
                    throw new InvalidOperationException(
                        "Scene mesh render atom geometry slice is out of range.");
                if ((ulong)atom.BaseIndex + (ulong)atom.TriangleCount * 3 > indexCount)
                    throw new InvalidOperationException(
                        "Scene mesh render atom index range is out of bounds.");
            }
            else
            {
                if (atom.BaseVertex >= (uint)ModelBuilder.MaxVertices ||
                    atom.GeometrySliceLength > (uint)ModelBuilder.MaxVertices ||
                    (atom.GeometrySliceLength > 0 &&
                     (ulong)atom.BaseVertex + atom.GeometrySliceLength >
                         (uint)ModelBuilder.MaxVertices))
                    throw new InvalidOperationException(
                        "Scene mesh render atom vertex range is out of range.");
                if ((ulong)atom.BaseIndex + (ulong)atom.TriangleCount * 3 >
                    (ulong)ModelBuilder.MaxTriangles * 3)
                    throw new InvalidOperationException(
                        "Scene mesh render atom index range is out of bounds.");
            }
            if (materialSlots > 0 && atom.MaterialId >= (uint)materialSlots)
                throw new InvalidOperationException(
                    "Scene mesh render atom material id is out of range.");
        }
    }

    public static void RequireFinite(float value, string name)
    {
        if (!float.IsFinite(value))
            throw new InvalidOperationException($"{name} must be a finite number.");
    }

    public static void RequireFinite(Vec3 value, string name)
    {
        RequireFinite(value.X, name);
        RequireFinite(value.Y, name);
        RequireFinite(value.Z, name);
    }

    public static void RequireFinite(Quat value, string name)
    {
        RequireFinite(value.X, name);
        RequireFinite(value.Y, name);
        RequireFinite(value.Z, name);
        RequireFinite(value.W, name);
    }

    internal static float[] IdentityMatrix() => new[]
    {
        1f, 0f, 0f, 0f,
        0f, 1f, 0f, 0f,
        0f, 0f, 1f, 0f,
        0f, 0f, 0f, 1f,
    };

    internal static float[] SnapshotMatrix(float[]? values, string name)
    {
        if (values is null)
            throw new InvalidOperationException($"{name} must not be null.");
        if (values.Length != 16)
            throw new InvalidOperationException($"{name} must have 16 values.");
        foreach (var value in values)
            RequireFinite(value, name);
        return (float[])values.Clone();
    }

    public static void ValidateString(string? value)
    {
        if (value is null) return;
        var bytes = Encoding.UTF8.GetBytes(value);
        if (bytes.Length > MaxStringBytes)
            throw new InvalidOperationException($"Resource string exceeds {MaxStringBytes} UTF-8 bytes.");
    }

    public static void WriteString(BinaryWriter writer, string? value)
    {
        var text = value ?? string.Empty;
        var bytes = Encoding.UTF8.GetBytes(text);
        if (bytes.Length > MaxStringBytes)
            throw new InvalidOperationException($"Resource string exceeds {MaxStringBytes} UTF-8 bytes.");
        writer.Write(bytes.Length);
        writer.Write(bytes);
    }

    public static BuiltResource Serialize(ResourceType type, Action<BinaryWriter> writeBody)
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, leaveOpen: true))
        {
            writer.Write(Magic);
            writeBody(writer);
            writer.Flush();
        }
        if (stream.Length > MaxPayloadBytes)
            throw new InvalidOperationException("Built resource exceeds the payload size limit.");
        return new BuiltResource(type, stream.ToArray());
    }
}
