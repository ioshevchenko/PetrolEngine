using System.Runtime.Loader;

namespace Petrol;

// Native-callable bridge for managed mounts, analogous to ModeHost for GameMode.
internal static class MountHost
{
    private static readonly object s_sync = new();
    private static readonly Dictionary<int, ResourceLoader> s_loaders = new();
    private static readonly Dictionary<int, BuiltResourceLoader> s_builtLoaders = new();
    private static readonly Dictionary<int, SessionState> s_sessions = new();
    private static int s_nextLoaderId;
    private static int s_nextSessionId;
    private static int s_activeSessionId;

    private sealed class MountLoaders
    {
        public List<int> Loaders { get; } = new();
        public List<int> BuiltLoaders { get; } = new();
        public List<long> ComponentTokens { get; } = new();
    }

    private sealed class SessionState
    {
        public string ContextName = string.Empty;
        public List<BaseGameMount> Mounts { get; } = new();
        public HashSet<Type> KnownTypes { get; } = new();
        public Dictionary<int, MountLoaders> MountLoaders { get; } = new();
    }

    public static int OpenSession(string contextName)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(contextName);
        lock (s_sync)
        {
            foreach (var pair in s_sessions)
            {
                if (pair.Value.ContextName != contextName) continue;
                s_activeSessionId = pair.Key;
                return pair.Key;
            }
            var id = ++s_nextSessionId;
            s_sessions[id] = new SessionState { ContextName = contextName };
            s_activeSessionId = id;
            return id;
        }
    }

    public static void SelectSession(int sessionId)
    {
        lock (s_sync)
        {
            if (s_sessions.ContainsKey(sessionId))
                s_activeSessionId = sessionId;
        }
    }

    public static int Discover()
    {
        if (!MountNative.IsBound)
            throw new InvalidOperationException("Mount native calls were not registered.");

        var session = CurrentSession();
        var context = AssemblyLoadContext.All.FirstOrDefault(candidate => candidate.Name == session.ContextName)
            ?? throw new InvalidOperationException("The mount assembly has no load context.");
        foreach (var assembly in context.Assemblies.ToArray())
        {
            foreach (var type in assembly.GetTypes())
            {
                if (type.IsAbstract || type.ContainsGenericParameters || !type.IsSubclassOf(typeof(BaseGameMount)))
                    continue;
                if (!session.KnownTypes.Add(type))
                    continue;
                if (type.GetConstructor(Type.EmptyTypes) is null)
                    throw new InvalidOperationException(
                        $"Mount type {type.FullName} needs a public parameterless constructor.");
                session.Mounts.Add((BaseGameMount)Activator.CreateInstance(type)!);
            }
        }
        return session.Mounts.Count;
    }

    public static int GetMountCount() => CurrentSession().Mounts.Count;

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
                foreach (var session in s_sessions.Values)
                {
                    foreach (var tracked in session.MountLoaders.Values)
                        count += tracked.Loaders.Count + tracked.BuiltLoaders.Count;
                }
                return count;
            }
        }
    }

    internal static void TrackMountLoader(int index, int loaderId, bool built)
    {
        lock (s_sync)
        {
            var session = CurrentSessionUnsafe();
            if (!session.MountLoaders.TryGetValue(index, out var tracked))
            {
                tracked = new MountLoaders();
                session.MountLoaders[index] = tracked;
            }
            if (built)
                tracked.BuiltLoaders.Add(loaderId);
            else
                tracked.Loaders.Add(loaderId);
        }
    }

    internal static void TrackMountComponent(int index, long token)
    {
        lock (s_sync)
        {
            var session = CurrentSessionUnsafe();
            if (!session.MountLoaders.TryGetValue(index, out var tracked))
            {
                tracked = new MountLoaders();
                session.MountLoaders[index] = tracked;
            }
            tracked.ComponentTokens.Add(token);
        }
    }

    internal static void ReleaseMountLoaders(int index)
    {
        MountLoaders? tracked;
        lock (s_sync)
        {
            var session = CurrentSessionUnsafe();
            if (!session.MountLoaders.Remove(index, out tracked))
                return;
            foreach (var id in tracked.Loaders)
                s_loaders.Remove(id);
            foreach (var id in tracked.BuiltLoaders)
                s_builtLoaders.Remove(id);
        }
        foreach (var token in tracked.ComponentTokens)
            ComponentRegistry.UnregisterToken(token);
    }

    private static SessionState CurrentSession()
    {
        lock (s_sync)
        {
            return CurrentSessionUnsafe();
        }
    }

    private static SessionState CurrentSessionUnsafe()
    {
        if (s_sessions.TryGetValue(s_activeSessionId, out var session))
            return session;
        throw new InvalidOperationException("No active C# mount session.");
    }

    private static BaseGameMount Get(int index)
    {
        var session = CurrentSession();
        if (index < 0 || index >= session.Mounts.Count)
            throw new ArgumentOutOfRangeException(nameof(index));
        return session.Mounts[index];
    }
}
