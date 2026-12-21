namespace Petrol;

internal enum ScenePropertyKind : byte
{
    Bool = 0,
    Int64 = 1,
    Float = 2,
    String = 3,
    Vec3 = 4,
    EntityRef = 5,
}

internal readonly record struct ScenePropertyValueData(
    ScenePropertyKind Kind,
    bool BoolValue,
    long Int64Value,
    float FloatValue,
    string StringValue,
    Vec3 Vec3Value,
    uint LocalId);

// Typed access to a component descriptor's properties. Entity references resolve into the
// same SceneInstance that owns the component.
public sealed class ComponentPropertyReader
{
    private readonly SceneInstance _instance;
    private readonly IReadOnlyDictionary<string, ScenePropertyValueData> _values;

    internal ComponentPropertyReader(SceneInstance instance,
        IReadOnlyDictionary<string, ScenePropertyValueData> values)
    {
        _instance = instance;
        _values = values;
    }

    public bool Has(string name) => _values.ContainsKey(name);

    public bool GetBool(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return false;
        RequireKind(name, value, ScenePropertyKind.Bool);
        return value.BoolValue;
    }

    public int GetInt(string name) => checked((int)GetLong(name));

    public long GetLong(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return 0;
        RequireKind(name, value, ScenePropertyKind.Int64);
        return value.Int64Value;
    }

    public float GetFloat(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return 0f;
        if (value.Kind == ScenePropertyKind.Int64) return value.Int64Value;
        RequireKind(name, value, ScenePropertyKind.Float);
        return value.FloatValue;
    }

    public string GetString(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return string.Empty;
        RequireKind(name, value, ScenePropertyKind.String);
        return value.StringValue;
    }

    public Vec3 GetVec3(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return default;
        RequireKind(name, value, ScenePropertyKind.Vec3);
        return value.Vec3Value;
    }

    public GameObject? GetEntity(string name)
    {
        if (!_values.TryGetValue(name, out var value)) return null;
        RequireKind(name, value, ScenePropertyKind.EntityRef);
        return value.LocalId == 0 ? null : _instance.FindByLocalId(value.LocalId);
    }

    private static void RequireKind(string name, ScenePropertyValueData value, ScenePropertyKind expected)
    {
        if (value.Kind != expected)
            throw new InvalidOperationException(
                $"Scene property '{name}' is {value.Kind}, expected {expected}.");
    }
}

public sealed class ComponentRegistration : IDisposable
{
    internal ComponentRegistration(string typeId, long token)
    {
        TypeId = typeId;
        Token = token;
    }

    public string TypeId { get; }
    internal long Token { get; }
    public void Dispose() => ComponentRegistry.Unregister(this);
}

// Explicit component factories registered by mounts or game code. No reflection-based
// instantiation is used; registration entries are removed on Unmount().
public static class ComponentRegistry
{
    private sealed class Entry
    {
        public string TypeId = string.Empty;
        public long Token;
        public Func<Component> Create = null!;
        public Action<Component, ComponentPropertyReader>? Configure;
    }

    private static readonly Dictionary<string, Entry> s_entries = new();
    private static long s_nextToken;

    public static ComponentRegistration Register<T>(string typeId,
        Action<T, ComponentPropertyReader>? configure = null) where T : Component, new()
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(typeId);
        var token = Interlocked.Increment(ref s_nextToken);
        var entry = new Entry
        {
            TypeId = typeId,
            Token = token,
            Create = static () => new T(),
            Configure = configure is null
                ? null
                : (component, reader) => configure((T)component, reader),
        };
        lock (s_entries) s_entries[typeId] = entry;
        return new ComponentRegistration(typeId, token);
    }

    public static void Unregister(ComponentRegistration registration)
    {
        ArgumentNullException.ThrowIfNull(registration);
        lock (s_entries)
        {
            if (s_entries.TryGetValue(registration.TypeId, out var current) &&
                current.Token == registration.Token)
                s_entries.Remove(registration.TypeId);
        }
    }

    public static bool IsRegistered(string typeId)
    {
        lock (s_entries) return s_entries.ContainsKey(typeId);
    }

    internal static void UnregisterToken(long token)
    {
        if (token == 0) return;
        lock (s_entries)
        {
            foreach (var pair in s_entries)
            {
                if (pair.Value.Token != token) continue;
                s_entries.Remove(pair.Key);
                break;
            }
        }
    }

    internal static bool TryCreate(string typeId, out Func<Component>? create,
        out Action<Component, ComponentPropertyReader>? configure)
    {
        lock (s_entries)
        {
            if (s_entries.TryGetValue(typeId, out var entry))
            {
                create = entry.Create;
                configure = entry.Configure;
                return true;
            }
        }
        create = null;
        configure = null;
        return false;
    }

    internal static void Clear()
    {
        lock (s_entries) s_entries.Clear();
    }
}

// Options applied when instantiating a Scene or Prefab through Scene.Instantiate.
public sealed class InstantiateOptions
{
    public Vec3 Position { get; set; }
    public Quat Rotation { get; set; } = Quat.Identity;
    public Vec3 Scale { get; set; } = new(1f, 1f, 1f);
    public GameObject? Parent { get; set; }
    public bool StartEnabled { get; set; } = true;
    public IReadOnlyDictionary<string, object>? Overrides { get; set; }
}

public readonly struct ScheduleHandle
{
    private readonly SceneInstance? _owner;
    private readonly long _id;

    internal ScheduleHandle(SceneInstance owner, long id)
    {
        _owner = owner;
        _id = id;
    }

    public static ScheduleHandle None => default;
    public bool IsActive => _owner is not null && _owner.IsScheduleActive(_id);
    public void Cancel() => _owner?.CancelSchedule(_id);
}

// One interactive scene instance. Each instance owns an isolated LocalId -> GameObject map,
// its component instances and its Schedule timers.
public sealed class SceneInstance
{
    private sealed class ScheduledCallback
    {
        public long Id;
        public float Remaining;
        public Action Callback = null!;
        public bool Cancelled;
    }

    private readonly ulong _token;
    private readonly InstantiateOptions? _options;
    private readonly bool _startEnabled;
    private readonly List<GameObject> _objects = new();
    private readonly Dictionary<uint, GameObject> _byLocalId = new();
    private readonly List<(GameObject GameObject, Component Component)> _components = new();
    private readonly List<ScheduledCallback> _schedules = new();
    private long _nextScheduleId;
    private bool _alive = true;
    private bool _activated;
    private bool _nativeReleased;

    internal SceneInstance(ulong token, InstantiateOptions? options = null)
    {
        _token = token;
        _options = options;
        _startEnabled = options?.StartEnabled ?? true;
    }

    public bool IsAlive => _alive;
    public bool IsActivated => _activated;
    public IReadOnlyList<GameObject> Objects => _objects;

    public GameObject? FindByLocalId(uint localId) =>
        _byLocalId.TryGetValue(localId, out var gameObject) ? gameObject : null;

    public ScheduleHandle Schedule(float delaySeconds, Action callback)
    {
        ArgumentNullException.ThrowIfNull(callback);
        if (!_alive) return ScheduleHandle.None;
        if (!float.IsFinite(delaySeconds))
            throw new ArgumentOutOfRangeException(nameof(delaySeconds),
                "Schedule delay must be finite.");
        var entry = new ScheduledCallback
        {
            Id = ++_nextScheduleId,
            Remaining = MathF.Max(0f, delaySeconds),
            Callback = callback,
        };
        _schedules.Add(entry);
        return new ScheduleHandle(this, entry.Id);
    }

    internal void BuildFromNative()
    {
        var objectCount = Native.GetSceneInstanceObjectCount(_token);
        var records = new List<(int Index, GameObject Object)>(Math.Max(0, objectCount));
        var rootObjects = new List<GameObject>();
        for (var i = 0; i < objectCount; ++i)
        {
            var handle = Native.GetSceneInstanceObjectHandle(_token, i);
            if (handle == 0) continue;
            var gameObject = Scene.Wrap(handle);
            gameObject.SceneInstance = this;
            _objects.Add(gameObject);
            var localId = Native.GetSceneInstanceObjectLocalId(_token, i);
            if (localId != 0)
                _byLocalId[localId] = gameObject;
            if (Native.GetSceneInstanceObjectParentLocalId(_token, i) == 0)
                rootObjects.Add(gameObject);
            records.Add((i, gameObject));
        }

        ApplyInstantiateOptions(rootObjects);

        // Phase 3/4: create every component for every entity and apply its typed properties.
        // OnStart is deliberately delayed until all entities and components exist (and remains
        // deferred until Activate() when StartEnabled was false).
        foreach (var (index, gameObject) in records)
        {
            var componentCount = Native.GetSceneInstanceObjectComponentCount(_token, index);
            for (var c = 0; c < componentCount; ++c)
            {
                var typeId = Native.GetSceneInstanceComponentType(_token, index, c);
                if (string.IsNullOrEmpty(typeId)) continue;
                if (!ComponentRegistry.TryCreate(typeId, out var create, out var configure))
                {
                    Engine.Log($"SceneInstance: no component factory registered for '{typeId}'.");
                    continue;
                }
                var component = create!();
                component.GameObject = gameObject;
                component.SceneInstance = this;
                gameObject.AttachSceneComponent(component);
                _components.Add((gameObject, component));
                if (configure is not null)
                {
                    var properties = ReadProperties(index, c);
                    ApplyPropertyOverrides(typeId, properties);
                    configure(component, new ComponentPropertyReader(this, properties));
                }
            }
        }

        if (_startEnabled)
            Activate();
    }

    // Runs OnStart for every component once all objects and components exist. With
    // StartEnabled=false callers may configure components first and then call Activate().
    public void Activate()
    {
        if (!_alive || _activated) return;
        _activated = true;
        foreach (var (_, component) in _components.ToArray())
        {
            if (!_alive) break;
            Component.Invoke(component.OnStart);
        }
    }

    private void ApplyInstantiateOptions(List<GameObject> rootObjects)
    {
        if (_options is null || rootObjects.Count == 0) return;
        var parent = _options.Parent;
        var parentPos = parent is not null ? parent.Transform.Position : new Vec3(0f, 0f, 0f);
        var parentRot = parent is not null ? parent.Transform.Rotation : Quat.Identity;
        var parentScale = parent is not null ? parent.Transform.Scale : new Vec3(1f, 1f, 1f);
        var scale = QuatMath.Scale(_options.Scale, 1f);
        var combinedScale = new Vec3(scale.X * parentScale.X, scale.Y * parentScale.Y,
            scale.Z * parentScale.Z);
        foreach (var gameObject in rootObjects)
        {
            var localPos = gameObject.Transform.Position;
            var localRot = gameObject.Transform.Rotation;
            var scaledLocal = QuatMath.Scale(localPos, 1f);
            scaledLocal = new Vec3(scaledLocal.X * _options.Scale.X,
                scaledLocal.Y * _options.Scale.Y, scaledLocal.Z * _options.Scale.Z);
            var offset = QuatMath.Add(_options.Position, QuatMath.Rotate(_options.Rotation, scaledLocal));
            var worldPos = QuatMath.Add(parentPos, QuatMath.Rotate(parentRot, offset));
            var worldRot = QuatMath.Multiply(parentRot,
                QuatMath.Multiply(_options.Rotation, localRot));
            gameObject.Transform.Position = worldPos;
            gameObject.Transform.Rotation = QuatMath.Normalize(worldRot);
            gameObject.Transform.Scale = combinedScale;
        }
    }

    private void ApplyPropertyOverrides(string typeId,
        Dictionary<string, ScenePropertyValueData> properties)
    {
        var overrides = _options?.Overrides;
        if (overrides is null || overrides.Count == 0) return;
        foreach (var pair in overrides)
        {
            var name = pair.Key;
            string? propertyName = null;
            if (properties.ContainsKey(name))
            {
                propertyName = name;
            }
            else if (name.StartsWith(typeId + ".", StringComparison.Ordinal))
            {
                var candidate = name[(typeId.Length + 1)..];
                if (candidate.Length != 0) propertyName = candidate;
            }
            else if (!name.Contains('.') && !name.StartsWith("Entity.", StringComparison.Ordinal))
            {
                // Top-level override keys apply to any component property with that name,
                // including properties not declared in the prefab's defaults.
                propertyName = name;
            }
            if (propertyName is null) continue;
            if (!TryConvertOverrideValue(pair.Value, out var value)) continue;
            properties[propertyName] = value;
        }
    }

    private bool TryConvertOverrideValue(object? value, out ScenePropertyValueData data)
    {
        switch (value)
        {
        case null:
            break;
        case bool b:
            data = new ScenePropertyValueData(ScenePropertyKind.Bool, b, 0, 0f,
                string.Empty, default, 0);
            return true;
        case int i:
            data = new ScenePropertyValueData(ScenePropertyKind.Int64, false, i, 0f,
                string.Empty, default, 0);
            return true;
        case long l:
            data = new ScenePropertyValueData(ScenePropertyKind.Int64, false, l, 0f,
                string.Empty, default, 0);
            return true;
        case float f:
            data = new ScenePropertyValueData(ScenePropertyKind.Float, false, 0, f,
                string.Empty, default, 0);
            return true;
        case double d:
            data = new ScenePropertyValueData(ScenePropertyKind.Float, false, 0, (float)d,
                string.Empty, default, 0);
            return true;
        case string text:
            data = new ScenePropertyValueData(ScenePropertyKind.String, false, 0, 0f,
                text, default, 0);
            return true;
        case Vec3 vec:
            data = new ScenePropertyValueData(ScenePropertyKind.Vec3, false, 0, 0f,
                string.Empty, vec, 0);
            return true;
        case EntityRef entityRef:
            data = new ScenePropertyValueData(ScenePropertyKind.EntityRef, false, 0, 0f,
                string.Empty, default, entityRef.LocalId);
            return true;
        case GameObject target:
            data = new ScenePropertyValueData(ScenePropertyKind.EntityRef, false, 0, 0f,
                string.Empty, default, LocalIdOf(target));
            return true;
        }
        data = default;
        return false;
    }

    private uint LocalIdOf(GameObject? target)
    {
        if (target is null) return 0;
        foreach (var pair in _byLocalId)
            if (ReferenceEquals(pair.Value, target)) return pair.Key;
        return 0;
    }

    private Dictionary<string, ScenePropertyValueData> ReadProperties(int objectIndex, int componentIndex)
    {
        var count = Native.GetSceneInstanceComponentPropertyCount(_token, objectIndex, componentIndex);
        var result = new Dictionary<string, ScenePropertyValueData>(Math.Max(0, count));
        for (var p = 0; p < count; ++p)
        {
            var name = Native.GetSceneInstancePropertyName(_token, objectIndex, componentIndex, p);
            if (string.IsNullOrEmpty(name)) continue;
            var rawKind = Native.GetSceneInstancePropertyKind(_token, objectIndex, componentIndex, p);
            if (rawKind < 0 || rawKind > (int)ScenePropertyKind.EntityRef) continue;
            var kind = (ScenePropertyKind)rawKind;
            ScenePropertyValueData value;
            switch (kind)
            {
            case ScenePropertyKind.Bool:
                value = new ScenePropertyValueData(kind,
                    Native.GetSceneInstancePropertyBool(_token, objectIndex, componentIndex, p),
                    0L, 0f, string.Empty, default, 0);
                break;
            case ScenePropertyKind.Int64:
                value = new ScenePropertyValueData(kind, false,
                    Native.GetSceneInstancePropertyInt64(_token, objectIndex, componentIndex, p),
                    0f, string.Empty, default, 0);
                break;
            case ScenePropertyKind.Float:
                value = new ScenePropertyValueData(kind, false, 0L,
                    Native.GetSceneInstancePropertyFloat(_token, objectIndex, componentIndex, p),
                    string.Empty, default, 0);
                break;
            case ScenePropertyKind.String:
                value = new ScenePropertyValueData(kind, false, 0L, 0f,
                    Native.GetSceneInstancePropertyString(_token, objectIndex, componentIndex, p),
                    default, 0);
                break;
            case ScenePropertyKind.Vec3:
                value = new ScenePropertyValueData(kind, false, 0L, 0f, string.Empty,
                    Native.GetSceneInstancePropertyVec3(_token, objectIndex, componentIndex, p), 0);
                break;
            case ScenePropertyKind.EntityRef:
                value = new ScenePropertyValueData(kind, false, 0L, 0f, string.Empty, default,
                    Native.GetSceneInstancePropertyEntity(_token, objectIndex, componentIndex, p));
                break;
            default:
                continue;
            }
            result[name] = value;
        }
        return result;
    }

    public void Destroy()
    {
        if (!_alive) return;
        // 1) Stop instance updates.
        _alive = false;
        Scene.UnregisterInstance(this);
        // 2) Cancel every scheduled timer for this instance.
        foreach (var scheduled in _schedules) scheduled.Cancelled = true;
        _schedules.Clear();
        // 3) Invoke OnDestroy on every component owner by this instance.
        foreach (var (gameObject, component) in _components.ToArray())
        {
            Component.Invoke(component.OnDestroy);
            gameObject.RemoveComponent(component);
        }
        _components.Clear();
        // 4) Release managed references and delete the instance's native GameObjects.
        foreach (var gameObject in _objects.ToArray())
        {
            gameObject.ClearComponentsSilently();
            gameObject.SceneInstance = null;
            gameObject.Destroy();
        }
        _objects.Clear();
        _byLocalId.Clear();
        ReleaseNativeOnly();
    }

    internal void ReleaseNativeOnly()
    {
        if (_nativeReleased) return;
        _nativeReleased = true;
        Native.ReleaseSceneInstance(_token);
    }

    internal void TickFixed(float dt)
    {
        if (!_alive || !_activated) return;
        foreach (var (_, component) in _components.ToArray())
        {
            if (!_alive) break;
            Component.Invoke(() => component.OnFixedUpdate(dt));
        }
    }

    internal void TickTimers(float dt)
    {
        if (!_alive) return;
        var step = MathF.Max(0f, dt);
        foreach (var scheduled in _schedules.ToArray())
        {
            if (!_alive) break;
            if (scheduled.Cancelled || !_schedules.Contains(scheduled)) continue;
            scheduled.Remaining -= step;
            if (scheduled.Remaining > 0f) continue;
            _schedules.Remove(scheduled);
            Component.Invoke(scheduled.Callback);
        }
    }

    internal void TickUpdate(float dt)
    {
        if (!_alive || !_activated) return;
        foreach (var (_, component) in _components.ToArray())
        {
            if (!_alive) break;
            Component.Invoke(() => component.OnUpdate(dt));
        }
    }

    internal void TickLateUpdate(float dt)
    {
        if (!_alive || !_activated) return;
        foreach (var (_, component) in _components.ToArray())
        {
            if (!_alive) break;
            Component.Invoke(() => component.OnLateUpdate(dt));
        }
    }

    internal bool IsScheduleActive(long id)
    {
        if (!_alive || id == 0) return false;
        foreach (var scheduled in _schedules)
            if (scheduled.Id == id && !scheduled.Cancelled) return true;
        return false;
    }

    internal void CancelSchedule(long id)
    {
        if (id == 0) return;
        for (var i = _schedules.Count - 1; i >= 0; --i)
        {
            if (_schedules[i].Id != id) continue;
            _schedules[i].Cancelled = true;
            _schedules.RemoveAt(i);
        }
    }
}
