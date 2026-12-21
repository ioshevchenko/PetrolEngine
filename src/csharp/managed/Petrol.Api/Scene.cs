namespace Petrol;

public static class Scene
{
    private static readonly Dictionary<ulong, GameObject> s_objects = new();
    private static bool s_clearing;

    // Returns null when the asset is unavailable.
    public static GameObject? Spawn(string assetPath, Vec3 pos)
    {
        if (s_clearing)
            throw new InvalidOperationException("The scene is being cleared.");
        var handle = Native.Spawn(assetPath, pos);
        return handle == 0 ? null : Wrap(handle);
    }

    // Applies every entity in a scene asset (for example a BSP map's worldspawn and props).
    public static bool Load(string assetPath)
    {
        if (s_clearing)
            throw new InvalidOperationException("The scene is being cleared.");
        return Native.LoadScene(assetPath);
    }

    public static IReadOnlyList<GameObject> FindAll() =>
        s_clearing ? Array.Empty<GameObject>() : Array.ConvertAll(Native.GetAllHandles(), Wrap);

    private static GameObject Wrap(ulong handle)
    {
        if (!s_objects.TryGetValue(handle, out var gameObject))
            s_objects.Add(handle, gameObject = new GameObject(handle));
        return gameObject;
    }

    internal static void Forget(GameObject gameObject)
    {
        if (s_objects.Remove(gameObject.Handle))
            gameObject.Detach();
    }

    internal static void Tick(Action<Component, float> callback, float dt)
    {
        foreach (var gameObject in s_objects.Values.ToArray())
        {
            if (gameObject.IsAlive)
                gameObject.Tick(callback, dt);
            else
                Forget(gameObject);
        }
    }

    internal static void Clear()
    {
        s_clearing = true;
        try
        {
            foreach (var gameObject in s_objects.Values.ToArray())
                Forget(gameObject);
        }
        finally { s_clearing = false; }
    }

    internal static bool IsClearing => s_clearing;
}

public readonly record struct SceneNodeInfo(string Name, int Depth, bool Visible);

public sealed class GameObject
{
    private readonly List<Component> _components = new();
    private bool _detached;

    internal GameObject(ulong handle)
    {
        Handle = handle;
        Transform = new Transform(handle);
        Animator = new Animator(handle);
    }

    public ulong Handle { get; }
    public string Name => Native.GetName(Handle);
    public Transform Transform { get; }
    public Animator Animator { get; }
    public int MeshCount => Native.GetMeshCount(Handle);
    public bool Visible
    {
        get => Native.IsVisible(Handle);
        set => Native.SetVisible(Handle, value);
    }
    public bool IsAlive => !_detached && Native.IsAlive(Handle);

    public IReadOnlyList<SceneNodeInfo> GetNodes() => Native.GetNodes(Handle);
    public void SetNodeVisible(string nodeName, bool visible) => Native.SetNodeVisible(Handle, nodeName, visible);

    public void Destroy()
    {
        if (_detached)
            return;
        Native.Destroy(Handle);
        Scene.Forget(this);
    }

    public T AddComponent<T>() where T : Component, new()
    {
        if (Scene.IsClearing || !IsAlive)
            throw new InvalidOperationException("Components require a live object in an active scene.");
        var component = new T { GameObject = this };
        _components.Add(component);
        Component.Invoke(component.OnStart);
        return component;
    }

    public T? GetComponent<T>() where T : Component => _components.OfType<T>().FirstOrDefault();

    internal void Tick(Action<Component, float> callback, float dt)
    {
        foreach (var component in _components.ToArray())
        {
            if (!IsAlive)
                break;
            Component.Invoke(() => callback(component, dt));
        }
    }

    internal void Detach()
    {
        _detached = true;
        var components = _components.ToArray();
        _components.Clear();
        foreach (var component in components)
            Component.Invoke(component.OnDestroy);
    }
}

public sealed class Transform
{
    private readonly ulong _handle;
    internal Transform(ulong handle) => _handle = handle;

    public Vec3 Position
    {
        get => Native.GetPosition(_handle);
        set => Native.SetPosition(_handle, value);
    }

    public Quat Rotation
    {
        get => Native.GetRotation(_handle);
        set => Native.SetRotation(_handle, value);
    }
}

public readonly record struct AnimatorSegmentInfo(
    string SegmentName, string StateName, ulong StateHash, float Elapsed, float Speed, bool Looping);

public readonly record struct AnimatorVarInfo(string Name, float Value);

public sealed class Animator
{
    private readonly ulong _handle;
    internal Animator(ulong handle) => _handle = handle;

    public bool Enabled
    {
        get => Native.IsAnimatorEnabled(_handle);
        set => Native.SetAnimatorEnabled(_handle, value);
    }

    public bool PlayState(string state) => Native.PlayState(_handle, state);
    public bool PlayState(ulong state) => Native.PlayState(_handle, state);
    public bool PlayRedirect(string redirect) => Native.PlayRedirect(_handle, redirect);
    public bool SetVar(string name, float value) => Native.SetVar(_handle, name, value);
    public void Stop() => Native.StopAnimator(_handle);

    // The animation machine exposes state identifiers as hashes. Pass them to PlayState.
    public IReadOnlyList<ulong> GetStates() => Native.GetStates(_handle);
    public string GetStateName(ulong state) => Native.GetStateName(_handle, state);
    public IReadOnlyList<AnimatorSegmentInfo> GetActiveSegments() => Native.GetActiveSegments(_handle);
    public IReadOnlyList<AnimatorVarInfo> GetGlobals() => Native.GetAnimatorGlobals(_handle);
    public IReadOnlyList<string> GetRedirects() => Native.GetAnimatorRedirects(_handle);
}

public abstract class Component
{
    public GameObject GameObject { get; internal set; } = null!;
    public Transform Transform => GameObject.Transform;

    public virtual void OnStart() { }
    public virtual void OnFixedUpdate(float fixedDt) { }
    public virtual void OnUpdate(float dt) { }
    public virtual void OnLateUpdate(float dt) { }
    public virtual void OnDestroy() { }

    internal static void Invoke(Action callback)
    {
        try { callback(); }
        catch (Exception error) { Engine.Log(error.ToString()); }
    }
}
