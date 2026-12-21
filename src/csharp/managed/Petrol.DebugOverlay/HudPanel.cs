using System.Globalization;
using Petrol;

namespace Petrol.DebugOverlay;

internal sealed class HudPanel
{
    private const float RefreshInterval = 0.1f;

    private readonly UiDocument _document;
    private float _smoothedDt = 1f / 60f;
    private float _elapsed = RefreshInterval;
    private string? _lastStats;
    private string? _lastCoords;
    private string? _lastObjects;
    private string? _lastTopStats;

    public HudPanel(UiDocument document)
    {
        _document = document;
    }

    public void Update(float dt, int objectCount, bool dockOpen)
    {
        if (dt > 0f && dt < 1f)
            _smoothedDt = _smoothedDt * 0.9f + dt * 0.1f;

        _elapsed += Math.Max(0f, dt);
        if (_elapsed < RefreshInterval)
            return;
        _elapsed = 0f;

        var fps = _smoothedDt > 0.0001f ? 1f / _smoothedDt : 0f;
        var ms = _smoothedDt * 1000f;

        if (dockOpen)
        {
            var topStats = string.Format(
                CultureInfo.InvariantCulture,
                "FPS {0:0.0} ({1:0.00} ms)  |  Objects {2}",
                fps,
                ms,
                objectCount);
            SetIfChanged("top_stats", topStats, ref _lastTopStats);
            return;
        }

        var stats = string.Format(
            CultureInfo.InvariantCulture,
            "FPS {0:0.0} | {1:0.00} ms",
            fps,
            ms);
        SetIfChanged("stats", stats, ref _lastStats);

        var camera = Camera.GetPosition();
        var coords = string.Format(
            CultureInfo.InvariantCulture,
            "Camera X {0:0.00} Y {1:0.00} Z {2:0.00}",
            camera.X,
            camera.Y,
            camera.Z);
        SetIfChanged("coords", coords, ref _lastCoords);

        var objects = string.Format(
            CultureInfo.InvariantCulture,
            "Objects {0}",
            objectCount);
        SetIfChanged("objects", objects, ref _lastObjects);
    }

    private void SetIfChanged(string elementId, string value, ref string? cache)
    {
        if (string.Equals(cache, value, StringComparison.Ordinal))
            return;
        cache = value;
        _document.SetText(elementId, value);
    }
}
