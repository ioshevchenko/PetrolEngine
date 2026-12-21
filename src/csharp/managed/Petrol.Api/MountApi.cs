namespace Petrol;

public enum ResourceType
{
    Model,
    Texture,
    Material,
    Sound,
    Scene,
    Prefab,
}

public delegate byte[]? ResourceLoader();

// A managed game mount mirrors the neutral IGameMount lifecycle. The host creates one
// instance per concrete subclass found in a plugin assembly and registers it with the
// engine's GameMountRegistry.
public abstract class BaseGameMount
{
    public abstract string Ident { get; }
    public abstract string Title { get; }
    public virtual uint SteamAppId => 0;

    public virtual string? InstallDirectory => null;
    public virtual bool IsInstalled =>
        !string.IsNullOrEmpty(InstallDirectory) && Directory.Exists(InstallDirectory);
    public bool IsMounted { get; private set; }

    public virtual void Initialize(InitializeContext context) { }
    public abstract void Mount(MountContext context);
    public virtual void Unmount() { }

    internal void SetMounted(bool mounted) => IsMounted = mounted;
}

public sealed class InitializeContext
{
    internal InitializeContext() { }

    public bool IsAppInstalled(uint appId) => MountNative.IsAppInstalled(appId);
    public string? GetAppDirectory(uint appId) => MountNative.GetAppDirectory(appId);
    public string? GetOverrideDirectory(string mountId) => MountNative.GetOverrideDirectory(mountId);
}

public static class MountDiagnostics
{
    public static int LoaderCount => MountHost.LoaderCount;
    public static int BuiltLoaderCount => MountHost.BuiltLoaderCount;
    public static int TrackedLoaderCount => MountHost.TrackedLoaderCount;
}

public sealed class MountContext
{
    private readonly int _mountIndex;

    internal MountContext(int mountIndex) => _mountIndex = mountIndex;

    internal void ReleaseLoaders() => MountHost.ReleaseMountLoaders(_mountIndex);

    internal void TrackLoader(int loaderId) => MountHost.TrackMountLoader(_mountIndex, loaderId, built: false);

    internal void TrackBuiltLoader(int loaderId) => MountHost.TrackMountLoader(_mountIndex, loaderId, built: true);

    // Copies arbitrary bytes into a synthetic asset entry.
    public void AddAsset(string path, string extension, byte[] bytes)
    {
        ArgumentNullException.ThrowIfNull(path);
        ArgumentNullException.ThrowIfNull(extension);
        ArgumentNullException.ThrowIfNull(bytes);
        if (!MountNative.AddAsset(path, extension, bytes))
            throw new InvalidOperationException($"Could not register mount asset '{path}.{extension}'.");
    }

    // Registers a lazily evaluated resource. The loader runs on the first native read.
    public void RegisterResourceLoader(ResourceType type, string path, ResourceLoader loader) =>
        RegisterResourceLoader(type, path, ExtensionFor(type), loader);

    public void RegisterResourceLoader(ResourceType type, string path, string extension, ResourceLoader loader)
    {
        ArgumentNullException.ThrowIfNull(path);
        ArgumentNullException.ThrowIfNull(extension);
        ArgumentNullException.ThrowIfNull(loader);
        var loaderId = MountHost.RegisterLoader(loader);
        if (!MountNative.RegisterLoader(path, extension, (int)type, loaderId))
        {
            MountHost.ReleaseLoader(loaderId);
            throw new InvalidOperationException($"Could not register {type} loader for '{path}.{extension}'.");
        }
        TrackLoader(loaderId);
    }

    // Registers a lazily evaluated canonical resource built by ModelBuilder/TextureBuilder/
    // MaterialBuilder/SceneBuilder. The loader runs on the first native resource read.
    public void RegisterResourceLoader(ResourceType type, string path, BuiltResourceLoader loader) =>
        RegisterResourceLoader(type, path, ExtensionFor(type), loader);

    public void RegisterResourceLoader(ResourceType type, string path, string extension, BuiltResourceLoader loader)
    {
        ArgumentNullException.ThrowIfNull(path);
        ArgumentNullException.ThrowIfNull(extension);
        ArgumentNullException.ThrowIfNull(loader);
        var loaderId = MountHost.RegisterBuiltLoader(loader);
        if (!MountNative.RegisterBuiltLoader(path, extension, (int)type, loaderId))
        {
            MountHost.ReleaseBuiltLoader(loaderId);
            throw new InvalidOperationException($"Could not register {type} builder loader for '{path}.{extension}'.");
        }
        TrackBuiltLoader(loaderId);
    }

    // Registers an explicit component factory used by Scene.Instantiate for this mount's
    // scene descriptors. Registrations are removed automatically on Unmount().
    public void RegisterComponent<T>(string typeId,
        Action<T, ComponentPropertyReader>? configure = null) where T : Component, new()
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(typeId);
        var registration = ComponentRegistry.Register(typeId, configure);
        MountHost.TrackMountComponent(_mountIndex, registration.Token);
    }

    public static string ExtensionFor(ResourceType type) => type switch
    {
        ResourceType.Model => "model",
        ResourceType.Texture => "texture",
        ResourceType.Material => "material",
        ResourceType.Sound => "sound",
        ResourceType.Scene => "scene",
        ResourceType.Prefab => "prefab",
        _ => throw new ArgumentOutOfRangeException(nameof(type), type, null),
    };
}
