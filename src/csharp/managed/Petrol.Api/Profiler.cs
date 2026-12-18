namespace Petrol;

public readonly record struct ProfileSection(
    string Name, string Category, double LastMs, double AvgMs, double MaxMs, int Calls);

public readonly record struct ProfileFrameStats(double LastMs, double AvgMs, double MaxMs);

public static class Profiler
{
    public static ProfileFrameStats GetFrameStats() => Native.GetProfileFrameStats();
    public static IReadOnlyList<ProfileSection> GetSections() => Native.GetProfileSections();
}
