using System.Runtime.Loader;

namespace Petrol;

// Per-host bridge for one C# GameMode. Instantiated once per CSharpHost context so
// mode reloads and concurrent overlays never share a single mode slot.
public sealed class ModeHost
{
    private GameMode? _mode;

    // Every C# GameMode is unconditionally sandboxed (no mode-declared trust bypass).
    public int Initialize(string assemblyPath, string contextName)
    {
        if (!Native.IsBound)
            throw new InvalidOperationException("Petrol native calls were not registered.");

        var context = !string.IsNullOrEmpty(contextName)
            ? AssemblyLoadContext.All.FirstOrDefault(candidate => candidate.Name == contextName)
              ?? throw new InvalidOperationException("The mode assembly load context was not found.")
            : AssemblyLoadContext.GetLoadContext(typeof(GameMode).Assembly)!;
        var directory = Path.GetDirectoryName(assemblyPath)!;
        // Packaged module layout: modules/<id>/modes/<mode>.dll may depend on shared
        // assemblies stored once in modules/<id>/mounts/. Search beside the mode first,
        // then the module's sibling mounts directory.
        var mountsDirectory = Path.GetFullPath(Path.Combine(directory, "..", "mounts"));
        var searchDirectories = new[]
        {
            directory,
            mountsDirectory,
        };

        var assemblyBytes = ReadAssemblyBytes(assemblyPath);
        ValidateOrThrow(assemblyBytes, assemblyPath);
        // Block unmanaged DLL resolution from sandboxed modes.
        context.ResolvingUnmanagedDll += static (_, _) => IntPtr.Zero;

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
            var depBytes = ReadAssemblyBytes(path);
            // Shared module libraries shipped beside the mode in the module's mounts directory
            // are module plugins (already loaded with the module's own trust); apply the strict
            // mode-assembly sandbox only to mode-local dependencies.
            var dependencyDirectory = Path.GetFullPath(Path.GetDirectoryName(path)!);
            if (!dependencyDirectory.Equals(mountsDirectory, StringComparison.OrdinalIgnoreCase))
                ValidateOrThrow(depBytes, path);
            using var depStream = new MemoryStream(depBytes, writable: false);
            return loadContext.LoadFromStream(depStream);
        };

        using var stream = new MemoryStream(assemblyBytes, writable: false);
        var assembly = context.LoadFromStream(stream);
        var modes = assembly.GetTypes().Where(type => !type.IsAbstract && !type.ContainsGenericParameters &&
            type.IsSubclassOf(typeof(GameMode))).ToArray();
        if (modes.Length != 1 || modes[0].GetConstructor(Type.EmptyTypes) is null)
            throw new InvalidOperationException("The assembly must contain one concrete GameMode with a public parameterless constructor.");
        _mode = (GameMode)Activator.CreateInstance(modes[0])!;
        return 1;
    }

    private static byte[] ReadAssemblyBytes(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var bytes = new byte[stream.Length];
        stream.ReadExactly(bytes);
        return bytes;
    }

    private static void ValidateOrThrow(byte[] bytes, string path)
    {
        var result = AssemblyValidator.Validate(bytes);
        if (!result.IsAllowed)
        {
            var summary = string.Join("; ", result.Violations.Take(5));
            throw new InvalidOperationException(
                $"Sandbox rejected assembly '{Path.GetFileName(path)}': {summary}");
        }
    }

    public void OnStart() => _mode?.OnStart();
    // Managed scene components/timers are ticked by the native Engine through
    // core::managedSceneRuntime() (EngineFixedUpdate/EngineUpdate/EngineLateUpdate),
    // not by ModeHost, so they also run over non-C# C++ runtimes.
    public void OnFixedUpdate(float dt) => _mode?.OnFixedUpdate(dt);

    public void OnUpdate(float dt) => _mode?.OnUpdate(dt);

    public void OnLateUpdate(float dt) => _mode?.OnLateUpdate(dt);

    public void OnSessionReset()
    {
        UI.Reset();
        Scene.Clear();
        _mode?.OnSessionReset();
    }

    public void OnShutdown()
    {
        try { _mode?.OnShutdown(); }
        finally
        {
            UI.Reset();
            Scene.Clear();
            _mode = null;
        }
    }
}
