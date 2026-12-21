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
}
