using System.Runtime.Loader;

namespace Petrol;

// Native-callable bridge for managed mounts, analogous to ModeHost for GameMode.
internal static class MountHost
{
    private static readonly object s_sync = new();
    private static readonly List<BaseGameMount> s_mounts = new();
    private static readonly HashSet<Type> s_knownTypes = new();
    private static readonly Dictionary<int, ResourceLoader> s_loaders = new();
    private static readonly Dictionary<int, BuiltResourceLoader> s_builtLoaders = new();
    private static readonly Dictionary<int, MountLoaders> s_mountLoaders = new();
    private static int s_nextLoaderId;

    private sealed class MountLoaders
    {
        public List<int> Loaders { get; } = new();
        public List<int> BuiltLoaders { get; } = new();
    }

    // Discovers and instantiates concrete BaseGameMount classes in plugin assemblies
    // already loaded into this Petrol.Api assembly load context.
    public static int Discover()
    {
        if (!MountNative.IsBound)
            throw new InvalidOperationException("Mount native calls were not registered.");

        var context = AssemblyLoadContext.GetLoadContext(typeof(BaseGameMount).Assembly)
            ?? throw new InvalidOperationException("The mount assembly has no load context.");
        foreach (var assembly in context.Assemblies.ToArray())
        {
            foreach (var type in assembly.GetTypes())
            {
                if (type.IsAbstract || type.ContainsGenericParameters || !type.IsSubclassOf(typeof(BaseGameMount)))
                    continue;
                if (!s_knownTypes.Add(type))
                    continue;
                if (type.GetConstructor(Type.EmptyTypes) is null)
                    throw new InvalidOperationException(
                        $"Mount type {type.FullName} needs a public parameterless constructor.");
                s_mounts.Add((BaseGameMount)Activator.CreateInstance(type)!);
            }
        }
        return s_mounts.Count;
    }

    public static int GetMountCount() => s_mounts.Count;

    public static string GetIdent(int index) => Get(index).Ident;

    public static string GetTitle(int index) => Get(index).Title;

    public static int GetSteamAppId(int index) => unchecked((int)Get(index).SteamAppId);

    public static string GetInstallDirectory(int index) => Get(index).InstallDirectory ?? string.Empty;

    public static int InitializeMount(int index)
    {
        var mount = Get(index);
        mount.Initialize(new InitializeContext());
        return 1;
    }

    public static int IsMountInstalled(int index) => Get(index).IsInstalled ? 1 : 0;

    public static int Mount(int index)
    {
        var mount = Get(index);
        // A successful remount replaces the previous mount's delegates for this index.
        ReleaseMountLoaders(index);
        var context = new MountContext(index);
        try
        {
            mount.Mount(context);
            mount.SetMounted(true);
            return 1;
        }
        catch
        {
            // Partial/failed mounts must not leave loader delegates alive in the host.
            context.ReleaseLoaders();
            mount.SetMounted(false);
            return 0;
        }
    }

    public static int Unmount(int index)
    {
        var mount = Get(index);
        try { mount.Unmount(); }
        finally
        {
            mount.SetMounted(false);
            ReleaseMountLoaders(index);
        }
        return 1;
    }

    public static int ResolveLoader(int loaderId)
    {
        ResourceLoader? loader;
        lock (s_sync)
        {
            if (!s_loaders.TryGetValue(loaderId, out loader))
                return 0;
        }
        try
        {
            var bytes = loader();
            if (bytes is null)
                return 0;
            return MountNative.ProvideLoaderBytes(bytes) ? 1 : 0;
        }
        catch
        {
            return 0;
        }
    }

    internal static int RegisterLoader(ResourceLoader loader)
    {
        lock (s_sync)
        {
            var id = ++s_nextLoaderId;
            s_loaders.Add(id, loader);
            return id;
        }
    }

    internal static void ReleaseLoader(int loaderId)
    {
        lock (s_sync) s_loaders.Remove(loaderId);
    }

    public static int ResolveBuiltLoader(int loaderId)
    {
        BuiltResourceLoader? loader;
        lock (s_sync)
        {
            if (!s_builtLoaders.TryGetValue(loaderId, out loader))
                return 0;
        }
        try
        {
            var resource = loader();
            if (resource is null)
                return 0;
            return MountNative.ProvideBuiltResource(resource.Type, resource.Payload) ? 1 : 0;
        }
        catch
        {
            return 0;
        }
    }

    internal static int RegisterBuiltLoader(BuiltResourceLoader loader)
    {
        lock (s_sync)
        {
            var id = ++s_nextLoaderId;
            s_builtLoaders.Add(id, loader);
            return id;
        }
    }

    internal static void ReleaseBuiltLoader(int loaderId)
    {
        lock (s_sync) s_builtLoaders.Remove(loaderId);
    }

    internal static int LoaderCount
    {
        get { lock (s_sync) return s_loaders.Count; }
    }

    internal static int BuiltLoaderCount
    {
        get { lock (s_sync) return s_builtLoaders.Count; }
    }

    internal static int TrackedLoaderCount
    {
        get
        {
            lock (s_sync)
            {
                var count = 0;
                foreach (var tracked in s_mountLoaders.Values)
                    count += tracked.Loaders.Count + tracked.BuiltLoaders.Count;
                return count;
            }
        }
    }

    internal static void TrackMountLoader(int index, int loaderId, bool built)
    {
        lock (s_sync)
        {
            if (!s_mountLoaders.TryGetValue(index, out var tracked))
            {
                tracked = new MountLoaders();
                s_mountLoaders[index] = tracked;
            }
            if (built)
                tracked.BuiltLoaders.Add(loaderId);
            else
                tracked.Loaders.Add(loaderId);
        }
    }

    internal static void ReleaseMountLoaders(int index)
    {
        lock (s_sync)
        {
            if (!s_mountLoaders.Remove(index, out var tracked))
                return;
            foreach (var id in tracked.Loaders)
                s_loaders.Remove(id);
            foreach (var id in tracked.BuiltLoaders)
                s_builtLoaders.Remove(id);
        }
    }

    private static BaseGameMount Get(int index)
    {
        if (index < 0 || index >= s_mounts.Count)
            throw new ArgumentOutOfRangeException(nameof(index));
        return s_mounts[index];
    }
}
