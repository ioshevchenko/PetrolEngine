using System.Runtime.Loader;

namespace Petrol;

// Each collectible Coral context gets its own copy of this bridge and the mode instance.
internal static class ModeHost
{
    private static GameMode? s_mode;

    public static int Initialize(string assemblyPath)
    {
        if (!Native.IsBound)
            throw new InvalidOperationException("Petrol native calls were not registered.");

        var context = AssemblyLoadContext.GetLoadContext(typeof(GameMode).Assembly)!;
        var directory = Path.GetDirectoryName(assemblyPath)!;
        // Packaged module layout: modules/<id>/modes/<mode>.dll may depend on shared
        // assemblies stored once in modules/<id>/mounts/. Search beside the mode first,
        // then the module's sibling mounts directory.
        var searchDirectories = new[]
        {
            directory,
            Path.GetFullPath(Path.Combine(directory, "..", "mounts")),
        };
        using var stream = OpenAssembly(assemblyPath);
        var resolver = new AssemblyDependencyResolver(assemblyPath);
        context.Resolving += (loadContext, name) =>
        {
            var path = resolver.ResolveAssemblyToPath(name);
            if (path is null || !File.Exists(path))
            {
                path = null;
                foreach (var searchDirectory in searchDirectories)
                {
                    var candidate = Path.Combine(searchDirectory, name.Name + ".dll");
                    if (File.Exists(candidate))
                    {
                        path = candidate;
                        break;
                    }
                }
            }
            if (path is null)
                return null;
            using var dependency = OpenAssembly(path);
            return loadContext.LoadFromStream(dependency);
        };
        var assembly = context.LoadFromStream(stream);
        var modes = assembly.GetTypes().Where(type => !type.IsAbstract && !type.ContainsGenericParameters &&
            type.IsSubclassOf(typeof(GameMode))).ToArray();
        if (modes.Length != 1 || modes[0].GetConstructor(Type.EmptyTypes) is null)
            throw new InvalidOperationException("The assembly must contain one concrete GameMode with a public parameterless constructor.");
        s_mode = (GameMode)Activator.CreateInstance(modes[0])!;
        return 1;
    }

    private static FileStream OpenAssembly(string path) =>
        new(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);

    public static void OnStart() => s_mode!.OnStart();
    public static void OnFixedUpdate(float dt)
    {
        s_mode!.OnFixedUpdate(dt);
        Scene.Tick(static (component, step) => component.OnFixedUpdate(step), dt);
    }

    public static void OnUpdate(float dt)
    {
        s_mode!.OnUpdate(dt);
        Scene.Tick(static (component, step) => component.OnUpdate(step), dt);
    }

    public static void OnLateUpdate(float dt)
    {
        s_mode!.OnLateUpdate(dt);
        Scene.Tick(static (component, step) => component.OnLateUpdate(step), dt);
    }

    public static void OnSessionReset()
    {
        UI.Reset();
        Scene.Clear();
        s_mode!.OnSessionReset();
    }

    public static void OnShutdown()
    {
        try { s_mode!.OnShutdown(); }
        finally
        {
            UI.Reset();
            Scene.Clear();
            s_mode = null;
        }
    }
}
