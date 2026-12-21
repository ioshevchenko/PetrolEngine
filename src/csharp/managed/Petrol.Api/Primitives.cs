using System.Collections;

namespace Petrol;

// Lightweight per-GameObject tag set used by gameplay code and Physics.Trace filters.
public sealed class TagSet : IEnumerable<string>
{
    private readonly HashSet<string> _tags = new(StringComparer.OrdinalIgnoreCase);

    public int Count => _tags.Count;
    public IReadOnlyCollection<string> Values => _tags;

    public bool Add(string tag)
    {
        if (string.IsNullOrWhiteSpace(tag)) return false;
        return _tags.Add(tag);
    }

    public bool Remove(string tag) =>
        !string.IsNullOrEmpty(tag) && _tags.Remove(tag);

    public bool Has(string tag) =>
        !string.IsNullOrEmpty(tag) && _tags.Contains(tag);

    public bool Contains(string tag) => Has(tag);

    public bool Set(string tag, bool enabled)
    {
        if (string.IsNullOrWhiteSpace(tag)) return false;
        if (enabled)
        {
            _tags.Add(tag);
            return true;
        }
        return _tags.Remove(tag);
    }

    public void Clear() => _tags.Clear();
    public List<string> ToList() => new(_tags);
    public string[] ToArray() => _tags.ToArray();

    public IEnumerator<string> GetEnumerator() => _tags.GetEnumerator();
    IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
}

// Game clock exposed to managed components. Now advances once per managed frame from the
// engine frame loop and is reset with the managed session.
public static class Time
{
    public static float Now { get; private set; }
    public static float DeltaTime { get; private set; }

    internal static void Advance(float dt)
    {
        DeltaTime = float.IsFinite(dt) && dt > 0f ? dt : 0f;
        Now += DeltaTime;
    }

    internal static void Reset()
    {
        Now = 0f;
        DeltaTime = 0f;
    }
}

// Timestamp in game time. Convert to float to read elapsed seconds since it was captured.
public readonly struct TimeSince
{
    private readonly float _since;

    public TimeSince(float since) => _since = since;

    public float Time => _since;
    public float Elapsed => global::Petrol.Time.Now - _since;
    public float Seconds => Elapsed;

    public static implicit operator float(TimeSince value) => value.Elapsed;
    public static implicit operator TimeSince(float since) => new(since);
}

// Timestamp in game time. Implicit bool conversion is true once the deadline has been reached.
public readonly struct TimeUntil
{
    private readonly float _until;

    public TimeUntil(float until) => _until = until;

    public float Time => _until;
    public float Remaining => _until - global::Petrol.Time.Now;
    public float Seconds => Remaining;
    public bool Expired => global::Petrol.Time.Now >= _until;
    public bool IsDue => Expired;

    public static implicit operator float(TimeUntil value) => value.Remaining;
    public static implicit operator bool(TimeUntil value) => value.Expired;
    public static implicit operator TimeUntil(float until) => new(until);
}

internal static class QuatMath
{
    public static Vec3 Rotate(Quat q, Vec3 v)
    {
        // v' = v + 2 * q.xyz x (q.xyz x v + q.w * v)
        var qx = q.X; var qy = q.Y; var qz = q.Z; var qw = q.W;
        var tx = 2f * (qy * v.Z - qz * v.Y);
        var ty = 2f * (qz * v.X - qx * v.Z);
        var tz = 2f * (qx * v.Y - qy * v.X);
        return new Vec3(
            v.X + qw * tx + (qy * tz - qz * ty),
            v.Y + qw * ty + (qz * tx - qx * tz),
            v.Z + qw * tz + (qx * ty - qy * tx));
    }

    public static Quat Multiply(Quat a, Quat b) => new(
        a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
        a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
        a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
        a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z);

    public static Quat Normalize(Quat q)
    {
        var length = MathF.Sqrt(q.X * q.X + q.Y * q.Y + q.Z * q.Z + q.W * q.W);
        if (!float.IsFinite(length) || length <= 1e-6f) return Quat.Identity;
        return new Quat(q.X / length, q.Y / length, q.Z / length, q.W / length);
    }

    public static Vec3 Add(Vec3 a, Vec3 b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
    public static Vec3 Subtract(Vec3 a, Vec3 b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
    public static Vec3 Scale(Vec3 a, Vec3 b) => new(a.X * b.X, a.Y * b.Y, a.Z * b.Z);
    public static Vec3 Scale(Vec3 a, float s) => new(a.X * s, a.Y * s, a.Z * s);
}
