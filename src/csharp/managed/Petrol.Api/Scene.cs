namespace Petrol;

// Neutral spawn marker added by scene loaders (for example Source BSP maps) so overlay
// tooling can teleport the camera to the map's actual spawn point.
public sealed class SceneSpawnPoint : Component
{
    [Property] public Vec3 Position { get; set; }
    [Property] public Vec3 Forward { get; set; } = new(1f, 0f, 0f);
}

public static class Scene
{
    private static readonly Dictionary<ulong, GameObject> s_objects = new();
    private static readonly List<SceneInstance> s_instances = new();
    private static bool s_clearing;
    private static double s_engineFixedAccumulator;

    internal static void EnsureBuiltinComponentsRegistered()
    {
        // Built-in neutral component used to carry map spawn metadata through SceneAssets.
        if (!ComponentRegistry.IsRegistered("engine.spawn_point"))
            ComponentRegistry.Register<SceneSpawnPoint>("engine.spawn_point");
    }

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

    // Creates an isolated interactive scene instance with its own LocalId -> GameObject map,
    // components and Schedule timers. Supports mount:// URIs and plain resource paths for both
    // Scene and Prefab resources. Nested prefabs are expanded with cycle/depth protection.
    public static SceneInstance? Instantiate(string assetPath, InstantiateOptions? options = null)
    {
        if (s_clearing)
            throw new InvalidOperationException("The scene is being cleared.");
        if (string.IsNullOrWhiteSpace(assetPath))
            return null;
        EnsureBuiltinComponentsRegistered();
        var token = Native.OpenSceneInstance(assetPath);
        if (token == 0)
        {
            var error = Native.TakeLastSceneInstanceError();
            if (!string.IsNullOrEmpty(error))
                throw new InvalidOperationException(error);
            return null;
        }
        SceneInstance? instance = null;
        try
        {
            instance = new SceneInstance(token, options);
            instance.BuildFromNative();
            s_instances.Add(instance);
            return instance;
        }
        catch
        {
            if (instance is { IsAlive: true })
                instance.Destroy();
            else
                Native.ReleaseSceneInstance(token);
            throw;
        }
    }

    public static IReadOnlyList<GameObject> FindAll() =>
        s_clearing ? Array.Empty<GameObject>() : Array.ConvertAll(Native.GetAllHandles(), Wrap);

    internal static GameObject Wrap(ulong handle)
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

    internal static void RegisterInstance(SceneInstance instance)
    {
        if (!s_instances.Contains(instance))
            s_instances.Add(instance);
    }

    internal static void UnregisterInstance(SceneInstance instance)
    {
        s_instances.Remove(instance);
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

    // Engine-driven managed scene phases. These are invoked by the native engine frame loop
    // through ManagedSceneRuntime, independently of ModeHost / the active IGameRuntime.
    internal static void EngineFixedUpdate(float dt)
    {
        Tick(static (component, step) => component.OnFixedUpdate(step), dt);
        foreach (var instance in s_instances.ToArray())
            if (instance.IsAlive) instance.TickFixed(dt);
    }

    internal static void EngineUpdate(float dt)
    {
        Time.Advance(dt);
        Tick(static (component, step) => component.OnUpdate(step), dt);
        foreach (var instance in s_instances.ToArray())
        {
            if (!instance.IsAlive) continue;
            instance.TickTimers(dt);
            instance.TickUpdate(dt);
        }
    }

    internal static void EngineLateUpdate(float dt)
    {
        Tick(static (component, step) => component.OnLateUpdate(step), dt);
        foreach (var instance in s_instances.ToArray())
            if (instance.IsAlive) instance.TickLateUpdate(dt);
    }

    internal static void EngineFrame(float dt)
    {
        const double fixedDt = 1.0 / 60.0;
        const int maxSteps = 5;
        if (float.IsFinite(dt))
            s_engineFixedAccumulator += Math.Clamp(dt, 0, fixedDt * maxSteps);
        for (var step = 0; step < maxSteps && s_engineFixedAccumulator >= fixedDt; ++step)
        {
            EngineFixedUpdate((float)fixedDt);
            s_engineFixedAccumulator -= fixedDt;
        }
        EngineUpdate(dt);
        EngineLateUpdate(dt);
    }

    // Sensor enter/exit events routed from PhysicsWorld::step through ManagedSceneRuntime.
    internal static void EngineTrigger(int triggerBody, int otherBody, int entered)
    {
        if (s_clearing) return;
        var triggerHandle = Native.ResolveBodyHandle(unchecked((uint)triggerBody));
        if (triggerHandle == 0) return;
        var otherHandle = Native.ResolveBodyHandle(unchecked((uint)otherBody));
        if (otherHandle == 0) return;
        var trigger = Wrap(triggerHandle);
        var other = Wrap(otherHandle);
        if (!trigger.IsAlive || !other.IsAlive) return;
        if (trigger.SceneInstance is { IsAlive: false }) return;
        if (other.SceneInstance is { IsAlive: false }) return;
        trigger.InvokeTriggerListeners(other, entered != 0);
    }

    // Neutral interaction query: raycast through the physics scene, resolve the hit GameObject
    // and invoke its first IInteractable component. Explicit interfaces only — no reflection.
    public static bool TryInteract(Vec3 origin, Vec3 direction, float maxDistance,
        GameObject? activator = null)
    {
        if (s_clearing) return false;
        var hit = Physics.Raycast(origin, direction, maxDistance);
        if (hit is null) return false;
        var target = hit.Value.GameObject;
        if (target is null || !target.IsAlive) return false;
        if (target.SceneInstance is { IsAlive: false }) return false;
        var interactable = target.GetComponent<IInteractable>();
        if (interactable is null) return false;
        Component.Invoke(() => interactable.Interact(activator));
        return true;
    }

    // Neutral hooks exported to the engine's ManagedSceneRuntime seam (Lua Petrol.scene.*).
    internal static int EngineTryInteract(float ox, float oy, float oz,
        float dx, float dy, float dz, float maxDistance)
    {
        try
        {
            return TryInteract(new Vec3(ox, oy, oz), new Vec3(dx, dy, dz), maxDistance) ? 1 : 0;
        }
        catch (Exception error)
        {
            Engine.Log(error.ToString());
            return 0;
        }
    }

    internal static ulong EngineInstantiateScene(string assetPath)
    {
        try
        {
            var instance = Instantiate(assetPath);
            return instance is { IsAlive: true } ? instance.Token : 0;
        }
        catch (Exception error)
        {
            Engine.Log(error.ToString());
            return 0;
        }
    }

    internal static int EngineDestroySceneInstance(ulong token)
    {
        if (token == 0) return 0;
        foreach (var instance in s_instances.ToArray())
        {
            if (instance.Token != token) continue;
            try { instance.Destroy(); }
            catch (Exception error) { Engine.Log(error.ToString()); }
            return 1;
        }
        return 0;
    }

    internal static void EngineResetSession()
    {
        DestroyAllInstances();
        Clear();
        s_engineFixedAccumulator = 0;
        Time.Reset();
    }

    internal static void EngineShutdown()
    {
        DestroyAllInstances();
        Clear();
        s_engineFixedAccumulator = 0;
        Time.Reset();
    }

    private static void DestroyAllInstances()
    {
        foreach (var instance in s_instances.ToArray())
            instance.Destroy();
    }

    internal static void Clear()
    {
        s_clearing = true;
        try
        {
            DestroyAllInstances();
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
        Tags = new TagSet();
    }

    public ulong Handle { get; }
    public string Name => Native.GetName(Handle);
    public Transform Transform { get; }
    public Animator Animator { get; }
    public TagSet Tags { get; }
    public SceneInstance? SceneInstance { get; internal set; }
    public int MeshCount => Native.GetMeshCount(Handle);
    public bool Visible
    {
        get => Native.IsVisible(Handle);
        set => Native.SetVisible(Handle, value);
    }
    public bool IsAlive => !_detached && Native.IsAlive(Handle);

    public IReadOnlyList<SceneNodeInfo> GetNodes() => Native.GetNodes(Handle);
    public void SetNodeVisible(string nodeName, bool visible) => Native.SetNodeVisible(Handle, nodeName, visible);

    public GameObject? Parent
    {
        get
        {
            var parentHandle = Native.GetParent(Handle);
            if (parentHandle == 0) return null;
            var parent = Scene.Wrap(parentHandle);
            return parent.IsAlive ? parent : null;
        }
        set
        {
            var target = value is not null && value.IsAlive ? value.Handle : 0;
            if (!Native.SetParent(Handle, target))
                Engine.Log($"GameObject.Parent: rejected cycle or invalid parent for '{Name}'.");
        }
    }

    public IReadOnlyList<GameObject> Children
    {
        get
        {
            var count = Native.GetChildCount(Handle);
            if (count <= 0) return Array.Empty<GameObject>();
            var result = new List<GameObject>(count);
            for (var i = 0; i < count; ++i)
            {
                var childHandle = Native.GetChildHandle(Handle, i);
                if (childHandle == 0) continue;
                var child = Scene.Wrap(childHandle);
                if (child.IsAlive) result.Add(child);
            }
            return result;
        }
    }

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
        component.BindMetadata(typeof(T).Name, ComponentRegistry.GetAccessorsFor(typeof(T)));
        _components.Add(component);
        component.NotifyEnabled();
        Component.Invoke(component.OnStart);
        return component;
    }

    // Unconstrained so callers can also query explicit interfaces such as IInteractable and
    // ITriggerListener without reflection.
    public T? GetComponent<T>() => _components.OfType<T>().FirstOrDefault();

    public IReadOnlyList<T> GetComponents<T>() => _components.OfType<T>().ToArray();

    public void MoveKinematic(Vec3 targetPosition, Quat targetRotation, float dt) =>
        Native.MoveKinematic(Handle, targetPosition, targetRotation, dt);

    internal void InvokeTriggerListeners(GameObject other, bool entered)
    {
        if (_detached || !IsAlive) return;
        foreach (var component in _components.ToArray())
        {
            if (!component.Enabled) continue;
            if (component is not ITriggerListener listener) continue;
            if (component.GameObject is not null && !component.GameObject.IsAlive) continue;
            if (component.SceneInstance is { IsAlive: false }) continue;
            Component.Invoke(() =>
            {
                if (entered)
                    listener.OnTriggerEnter(other);
                else
                    listener.OnTriggerExit(other);
            });
        }
    }

    internal void AttachSceneComponent(Component component)
    {
        _components.Add(component);
    }

    internal void RemoveComponent(Component component)
    {
        _components.Remove(component);
    }

    internal void ClearComponentsSilently()
    {
        _components.Clear();
    }

    internal void Tick(Action<Component, float> callback, float dt)
    {
        foreach (var component in _components.ToArray())
        {
            if (!IsAlive)
                break;
            if (component.SceneInstance is not null)
                continue;
            if (!component.Enabled)
                continue;
            Component.Invoke(() => callback(component, dt));
        }
    }

    internal void Detach()
    {
        _detached = true;
        var components = _components.ToArray();
        _components.Clear();
        foreach (var component in components)
        {
            component.NotifyDisabled();
            Component.Invoke(component.OnDestroy);
        }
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

    public Vec3 LocalPosition
    {
        get => Native.GetLocalPosition(_handle);
        set => Native.SetLocalPosition(_handle, value);
    }

    public Quat LocalRotation
    {
        get => Native.GetLocalRotation(_handle);
        set => Native.SetLocalRotation(_handle, value);
    }

    public Vec3 Scale
    {
        get => Native.GetScale(_handle);
        set => Native.SetScale(_handle, value);
    }

    public void MoveKinematic(Vec3 targetPosition, Quat targetRotation, float dt) =>
        Native.MoveKinematic(_handle, targetPosition, targetRotation, dt);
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
    private bool _enabled = true;
    private bool _enabledNotified;
    private ComponentRegistry.PropertyAccessor[] _accessors = Array.Empty<ComponentRegistry.PropertyAccessor>();

    public GameObject GameObject { get; internal set; } = null!;
    public Transform Transform => GameObject.Transform;
    public SceneInstance? SceneInstance { get; internal set; }
    public string TypeId { get; internal set; } = string.Empty;

    public bool Enabled
    {
        get => _enabled;
        set
        {
            if (_enabled == value) return;
            _enabled = value;
            if (!CanNotifyLifecycle) return;
            if (value)
                NotifyEnabled();
            else
                NotifyDisabled();
        }
    }

    public IReadOnlyList<ComponentPropertyInfo> Properties
    {
        get
        {
            if (_accessors.Length == 0) return Array.Empty<ComponentPropertyInfo>();
            var result = new ComponentPropertyInfo[_accessors.Length];
            for (var i = 0; i < _accessors.Length; ++i)
                result[i] = new ComponentPropertyInfo(this, _accessors[i]);
            return result;
        }
    }

    private bool CanNotifyLifecycle =>
        GameObject is not null && GameObject.IsAlive &&
        (SceneInstance is null || SceneInstance.IsActivated);

    public virtual void OnEnabled() { }
    public virtual void OnDisabled() { }
    public virtual void OnStart() { }
    public virtual void OnFixedUpdate(float fixedDt) { }
    public virtual void OnUpdate(float dt) { }
    public virtual void OnLateUpdate(float dt) { }
    public virtual void OnDestroy() { }

    public ScheduleHandle Schedule(float delaySeconds, Action callback) =>
        SceneInstance?.Schedule(delaySeconds, callback) ?? throw new InvalidOperationException(
            "Component Schedule requires a live SceneInstance.");

    internal void BindMetadata(string typeId, ComponentRegistry.PropertyAccessor[] accessors)
    {
        TypeId = typeId;
        _accessors = accessors;
    }

    internal void NotifyEnabled()
    {
        if (!_enabled || _enabledNotified) return;
        _enabledNotified = true;
        Invoke(OnEnabled);
    }

    internal void NotifyDisabled()
    {
        if (!_enabledNotified) return;
        _enabledNotified = false;
        Invoke(OnDisabled);
    }

    internal static void Invoke(Action callback)
    {
        try { callback(); }
        catch (Exception error) { Engine.Log(error.ToString()); }
    }
}
