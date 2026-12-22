using System.IO;
using System.Linq;
using System.Text;
using Petrol;

namespace Petrol.DebugOverlay;

public sealed class DebugOverlay : GameMode
{
    private UiDocument? _document;
    private HudPanel? _hud;
    private ProfilerPanel? _profiler;
    private MountsPanel? _mounts;
    private SceneInspectorPanel? _sceneInspector;

    private bool _dockOpen;
    private bool _hierarchyVisible = true;
    private bool _inspectorVisible = true;
    private bool _profilerOpen;
    private bool _mountsOpen;

    public override void OnStart()
    {
        TryInitDocument();
    }

    public override void OnUpdate(float dt)
    {
        if (_document is null && !TryInitDocument())
            return;
        if (_document is null || !_document.IsOpen)
            return;

        if (Input.IsKeyPressed("F1"))
            SetDockOpen(!_dockOpen);
        if (Input.IsKeyPressed("F2"))
            SetProfilerOpen(!_profilerOpen);
        if (_mountsOpen && _dockOpen && Input.IsKeyPressed("E"))
            _mounts?.InteractWithScene();

        var objects = Scene.FindAll();
        _hud?.Update(dt, objects.Count, _dockOpen);

        if (_profilerOpen)
            _profiler?.Update(dt);

        if (_dockOpen)
        {
            if (_mountsOpen)
                _mounts?.Update(dt);
            if (_hierarchyVisible || _inspectorVisible)
                _sceneInspector?.Update(dt, objects);
        }
    }

    public override void OnSessionReset()
    {
        var wasDockOpen = _dockOpen;
        var wasHierarchy = _hierarchyVisible;
        var wasInspector = _inspectorVisible;
        var wasProfiler = _profilerOpen;
        var wasMounts = _mountsOpen;

        // Native sessionReset() has already closed the RmlUi document and dropped its callbacks.
        _document = null;
        _hud = null;
        _profiler = null;
        _mounts = null;
        _sceneInspector = null;

        if (TryInitDocument())
        {
            _hierarchyVisible = wasHierarchy;
            _inspectorVisible = wasInspector;
            _mountsOpen = wasMounts;
            SetDockOpen(wasDockOpen);
            SetProfilerOpen(wasProfiler);
        }
    }

    public override void OnShutdown()
    {
        _mounts?.Detach();
        _sceneInspector?.Detach();
        _document?.Close();
        _document = null;
        _hud = null;
        _profiler = null;
        _mounts = null;
        _sceneInspector = null;
        UI.SetInputMode(UiInputMode.Passthrough);
    }

    private bool TryInitDocument()
    {
        var rml = LoadResource(".DebugOverlay.rml")
            .Replace("/*__RCSS__*/", LoadResource(".DebugOverlay.rcss"), StringComparison.Ordinal);
        _document = UI.LoadFromString(rml);
        if (_document is null)
            return false;

        _hud = new HudPanel(_document);
        _profiler = new ProfilerPanel(_document);
        _mounts = new MountsPanel(_document);
        _sceneInspector = new SceneInspectorPanel(_document);

        _document.OnClick("tab_hierarchy", () => ToggleHierarchy());
        _document.OnClick("tab_inspector", () => ToggleInspector());
        _document.OnClick("tab_profiler", () => SetProfilerOpen(!_profilerOpen));
        _document.OnClick("tab_mounts", () => ToggleMounts());
        _document.OnClick("reload_btn", Engine.RequestReload);
        _document.OnClick("close_btn", () => SetDockOpen(false));

        SetDockOpen(false);
        SetProfilerOpen(false);
        return true;
    }

    private void SetDockOpen(bool open)
    {
        _dockOpen = open;
        ApplyDockVisibility();
        UI.SetInputMode(open ? UiInputMode.Interactive : UiInputMode.Passthrough);
        Input.SetMouseCapture(!open);
        if (open)
        {
            _mounts?.Invalidate();
            _sceneInspector?.Invalidate();
        }
    }

    private void ToggleHierarchy()
    {
        _hierarchyVisible = !_hierarchyVisible;
        ApplyDockVisibility();
        if (_hierarchyVisible)
            _sceneInspector?.Invalidate();
    }

    private void ToggleInspector()
    {
        _inspectorVisible = !_inspectorVisible;
        ApplyDockVisibility();
        if (_inspectorVisible)
            _sceneInspector?.Invalidate();
    }

    private void ToggleMounts()
    {
        _mountsOpen = !_mountsOpen;
        if (_mountsOpen)
            _profilerOpen = false;
        ApplyDockVisibility();
        if (_mountsOpen)
            _mounts?.Invalidate();
    }

    private void SetProfilerOpen(bool open)
    {
        _profilerOpen = open;
        if (_profilerOpen && _dockOpen)
            _mountsOpen = false;
        ApplyDockVisibility();
        if (open)
            _profiler?.Invalidate();
    }

    private void ApplyDockVisibility()
    {
        if (_document is null)
            return;

        _document.SetVisible("hud", !_dockOpen);
        _document.SetVisible("topbar", _dockOpen);
        _document.SetVisible("left_dock", _dockOpen && _hierarchyVisible);
        _document.SetVisible("right_dock", _dockOpen && _inspectorVisible);
        _document.SetVisible("mounts_panel", _dockOpen && _mountsOpen);
        _document.SetVisible("profiler_panel", _profilerOpen);
        _document.SetClass("profiler_panel", "docked", _dockOpen);

        _document.SetClass("tab_hierarchy", "active", _hierarchyVisible);
        _document.SetClass("tab_inspector", "active", _inspectorVisible);
        _document.SetClass("tab_profiler", "active", _profilerOpen);
        _document.SetClass("tab_mounts", "active", _mountsOpen);
    }

    internal static string Truncate(string value, int maxLength) =>
        value.Length <= maxLength ? value : value[..(maxLength - 1)] + "…";

    private static string LoadResource(string suffix)
    {
        var assembly = typeof(DebugOverlay).Assembly;
        var resource = assembly.GetManifestResourceNames()
            .Single(name => name.EndsWith(suffix, StringComparison.Ordinal));
        using var stream = assembly.GetManifestResourceStream(resource)
            ?? throw new InvalidOperationException($"Missing embedded resource {resource}.");
        using var reader = new StreamReader(stream, Encoding.UTF8);
        return reader.ReadToEnd();
    }
}
