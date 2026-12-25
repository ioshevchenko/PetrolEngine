namespace Petrol;

public readonly record struct RaycastHit(GameObject? GameObject, Vec3 Point, Vec3 Normal, float Distance, uint BodyId);

public interface ITriggerListener
{
    void OnTriggerEnter(GameObject other);
    void OnTriggerExit(GameObject other);
}

public interface IInteractable
{
    void Interact(GameObject? activator);
}

public static class Physics
{
    public static PhysicsTrace Trace { get; } = new();

    public static RaycastHit? Raycast(Vec3 origin, Vec3 direction, float maxDistance)
    {
        if (!float.IsFinite(origin.X) || !float.IsFinite(origin.Y) || !float.IsFinite(origin.Z))
            return null;
        if (!float.IsFinite(direction.X) || !float.IsFinite(direction.Y) || !float.IsFinite(direction.Z))
            return null;
        if (!float.IsFinite(maxDistance) || maxDistance <= 0f)
            return null;
        if (direction.X == 0f && direction.Y == 0f && direction.Z == 0f)
            return null;
        if (!Native.Raycast(origin, direction, maxDistance,
                out var handle, out var point, out var normal, out var distance, out var bodyId))
            return null;
        var gameObject = handle == 0 ? null : Scene.Wrap(handle);
        return new RaycastHit(gameObject, point, normal, distance, bodyId);
    }

    public static IReadOnlyList<GameObject> OverlapBox(Vec3 center, Vec3 halfExtents, Quat rotation)
    {
        if (!float.IsFinite(center.X) || !float.IsFinite(center.Y) || !float.IsFinite(center.Z) ||
            !float.IsFinite(halfExtents.X) || !float.IsFinite(halfExtents.Y) || !float.IsFinite(halfExtents.Z))
            return Array.Empty<GameObject>();
        if (halfExtents.X <= 0f || halfExtents.Y <= 0f || halfExtents.Z <= 0f)
            return Array.Empty<GameObject>();
        var handles = Native.OverlapBox(center, halfExtents, rotation);
        if (handles.Length == 0)
            return Array.Empty<GameObject>();
        var result = new List<GameObject>(handles.Length);
        var seen = new HashSet<ulong>();
        foreach (var handle in handles)
        {
            if (handle == 0 || !seen.Add(handle))
                continue;
            var gameObject = Scene.Wrap(handle);
            if (gameObject.IsAlive)
                result.Add(gameObject);
        }
        return result;
    }

    public static CharacterController CreateCharacterController(Vec3 position, float radius = 30f, float height = 165f)
    {
        if (!float.IsFinite(position.X) || !float.IsFinite(position.Y) || !float.IsFinite(position.Z))
            position = default;
        if (!float.IsFinite(radius) || radius <= 0f) radius = 30f;
        if (!float.IsFinite(height) || height <= 0f) height = 165f;
        var handle = Native.CreateCharacterController(position, radius, height);
        return new CharacterController(handle);
    }

    public static CharacterController CreateCharacterController(float radius = 30f, float height = 165f) =>
        CreateCharacterController(default, radius, height);
}

// Handle-based Jolt CharacterVirtual wrapper. Position is at the feet.
public sealed class CharacterController : IDisposable
{
    private ulong _handle;

    internal CharacterController(ulong handle) => _handle = handle;

    public CharacterController() : this(default, 30f, 165f) { }

    public CharacterController(Vec3 position, float radius = 30f, float height = 165f)
    {
        if (!IsFinite(position)) position = default;
        if (!float.IsFinite(radius) || radius <= 0f) radius = 30f;
        if (!float.IsFinite(height) || height <= 0f) height = 165f;
        _handle = Native.CreateCharacterController(position, radius, height);
    }

    public bool IsValid => _handle != 0;

    public Vec3 Position
    {
        get => _handle == 0 ? default : Native.CharacterControllerGetPosition(_handle);
        set
        {
            if (_handle == 0 || !IsFinite(value)) return;
            Native.CharacterControllerSetPosition(_handle, value);
        }
    }

    public Vec3 Velocity
    {
        get => _handle == 0 ? default : Native.CharacterControllerGetVelocity(_handle);
        set
        {
            if (_handle == 0 || !IsFinite(value)) return;
            Native.CharacterControllerSetVelocity(_handle, value);
        }
    }

    public bool IsOnGround => _handle != 0 && Native.CharacterControllerIsOnGround(_handle);
    public Vec3 GroundNormal => _handle == 0 ? new Vec3(0f, 0f, 1f)
                                             : Native.CharacterControllerGetGroundNormal(_handle);

    public void Move(float dt)
    {
        if (_handle == 0 || !float.IsFinite(dt) || dt <= 0f) return;
        Native.CharacterControllerMove(_handle, dt);
    }

    public bool SetSize(float radius, float height)
    {
        if (_handle == 0 || !float.IsFinite(radius) || !float.IsFinite(height) ||
            radius <= 0f || height <= 0f)
            return false;
        return Native.CharacterControllerSetSize(_handle, radius, height);
    }

    public void Dispose()
    {
        var handle = _handle;
        _handle = 0;
        if (handle != 0) Native.DestroyCharacterController(handle);
    }

    private static bool IsFinite(Vec3 v) =>
        float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);
}

// Fluent ray-query entry point: Physics.Trace.Ray(from, to).WithAnyTags(...).Run().
public sealed class PhysicsTrace
{
    public TraceRay Ray(Vec3 from, Vec3 to) => new(from, to);
}

public sealed class TraceRay
{
    private readonly Vec3 _from;
    private readonly Vec3 _to;
    private readonly List<string> _anyTags = new();
    private readonly List<string> _allTags = new();
    private readonly List<string> _withoutTags = new();
    private readonly HashSet<GameObject> _ignored = new();

    internal TraceRay(Vec3 from, Vec3 to)
    {
        _from = from;
        _to = to;
    }

    public TraceRay WithAnyTags(params string[] tags)
    {
        if (tags is not null)
            foreach (var tag in tags)
                if (!string.IsNullOrWhiteSpace(tag)) _anyTags.Add(tag);
        return this;
    }

    public TraceRay WithAllTags(params string[] tags)
    {
        if (tags is not null)
            foreach (var tag in tags)
                if (!string.IsNullOrWhiteSpace(tag)) _allTags.Add(tag);
        return this;
    }

    public TraceRay WithoutTags(params string[] tags)
    {
        if (tags is not null)
            foreach (var tag in tags)
                if (!string.IsNullOrWhiteSpace(tag)) _withoutTags.Add(tag);
        return this;
    }

    public TraceRay Ignore(GameObject? target)
    {
        if (target is not null) _ignored.Add(target);
        return this;
    }

    public TraceRay Ignore(params GameObject[] targets)
    {
        if (targets is not null)
            foreach (var target in targets)
                if (target is not null) _ignored.Add(target);
        return this;
    }

    public bool TryRun(out RaycastHit hit)
    {
        var result = Run();
        hit = result ?? default;
        return result is not null;
    }

    public RaycastHit? Run()
    {
        if (!IsFinite(_from) || !IsFinite(_to)) return null;
        var dx = _to.X - _from.X;
        var dy = _to.Y - _from.Y;
        var dz = _to.Z - _from.Z;
        var length = MathF.Sqrt(dx * dx + dy * dy + dz * dz);
        if (!float.IsFinite(length) || length <= 1e-6f) return null;
        var direction = new Vec3(dx / length, dy / length, dz / length);
        var hits = Native.RaycastAll(_from, direction, length);
        foreach (var nativeHit in hits)
        {
            var gameObject = nativeHit.Handle == 0 ? null : Scene.Wrap(nativeHit.Handle);
            if (gameObject is not null && !gameObject.IsAlive) continue;
            if (gameObject is not null)
            {
                if (_ignored.Contains(gameObject)) continue;
                var excluded = false;
                foreach (var tag in _withoutTags)
                {
                    if (!gameObject.Tags.Has(tag)) continue;
                    excluded = true;
                    break;
                }
                if (excluded) continue;
                if (_anyTags.Count > 0)
                {
                    var matched = false;
                    foreach (var tag in _anyTags)
                    {
                        if (!gameObject.Tags.Has(tag)) continue;
                        matched = true;
                        break;
                    }
                    if (!matched) continue;
                }
                if (_allTags.Count > 0)
                {
                    var matchedAll = true;
                    foreach (var tag in _allTags)
                    {
                        if (gameObject.Tags.Has(tag)) continue;
                        matchedAll = false;
                        break;
                    }
                    if (!matchedAll) continue;
                }
            }
            else if (_anyTags.Count > 0 || _allTags.Count > 0 || _ignored.Count > 0 ||
                     _withoutTags.Count > 0)
            {
                continue;
            }
            return new RaycastHit(gameObject, nativeHit.Point, nativeHit.Normal,
                nativeHit.Distance, nativeHit.BodyId);
        }
        return null;
    }

    private static bool IsFinite(Vec3 value) =>
        float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);
}
