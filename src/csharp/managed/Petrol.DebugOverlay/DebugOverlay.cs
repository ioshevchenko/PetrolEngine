using System.Globalization;
using System.Text;
using Petrol;

public sealed class DebugOverlay : GameMode
{
    private const int MaxMountRows = 8;
    private const int ObjectsPerPage = 8;
    private const int MaxProfilerRows = 16;
    private const double ProfilerRefreshInterval = 0.25;

    private UiDocument? _document;
    private bool _uiFailureLogged;
    private bool _panelOpen;
    private bool _profilerOpen;
    private double _profilerRefreshTimer;

    private double _smoothedFrameTime = 1.0 / 60.0;

    private int _selectedObjectIndex;
    private bool _objectSelectionInitialized;
    private int _objectPage;
    private ulong _trackedObjectHandle;
    private int _lastPlayedStateIndex = -1;
    private ulong _lastPlayedState;
    private bool _hasPlayedState;

    public override void OnStart()
    {
        UI.SetInputMode(UiInputMode.Passthrough);
        EnsureDocument();
    }

    public override void OnUpdate(float dt)
    {
        if (dt > 0f && float.IsFinite(dt))
        {
            var sample = Math.Min(dt, 0.25f);
            _smoothedFrameTime += (sample - _smoothedFrameTime) * Math.Min(1.0, sample / 0.25);
        }

        EnsureDocument();
        if (_document is not { } document)
            return;

        if (Input.IsKeyPressed("F1"))
        {
            _panelOpen = !_panelOpen;
            UI.SetInputMode(_panelOpen ? UiInputMode.Interactive : UiInputMode.Passthrough);
            document.SetVisible("panel", _panelOpen);
        }

        if (Input.IsKeyPressed("F2"))
        {
            _profilerOpen = !_profilerOpen;
            document.SetVisible("profiler_panel", _profilerOpen);
            _profilerRefreshTimer = ProfilerRefreshInterval;
        }

        var objects = Scene.FindAll();
        UpdateHud(document, objects);
        if (_panelOpen)
            UpdatePanel(document, objects);
        UpdateProfiler(document, dt);
    }

    public override void OnSessionReset()
    {
        _document = null;
        _panelOpen = false;
        _profilerOpen = false;
        _profilerRefreshTimer = 0;
        UI.SetInputMode(UiInputMode.Passthrough);
    }

    public override void OnShutdown()
    {
        _document?.Close();
        _document = null;
        _panelOpen = false;
        _profilerOpen = false;
        _profilerRefreshTimer = 0;
        UI.SetInputMode(UiInputMode.Passthrough);
    }

    private void EnsureDocument()
    {
        if (_document is not null)
            return;

        var rml = LoadResource(".rml");
        var rcss = LoadResource(".rcss");
        var document = UI.LoadFromString(rml.Replace("/*__RCSS__*/", rcss));
        if (document is null)
        {
            if (!_uiFailureLogged)
            {
                _uiFailureLogged = true;
                Engine.Log("Petrol.DebugOverlay: RmlUi is not available.");
            }
            return;
        }

        _document = document;
        RegisterCallbacks(document);
        document.SetVisible("panel", _panelOpen);
        document.SetVisible("profiler_panel", _profilerOpen);
    }

    private void RegisterCallbacks(UiDocument document)
    {
        for (var index = 0; index < MaxMountRows; ++index)
        {
            var captured = index;
            document.OnClick($"mount_btn_{captured}", () => ToggleMount(captured));
        }
        for (var row = 0; row < ObjectsPerPage; ++row)
        {
            var captured = row;
            document.OnClick($"obj_row_{captured}", () => SelectObjectOnPage(captured));
        }
        document.OnClick("page_prev", () => ChangePage(-1));
        document.OnClick("page_next", () => ChangePage(1));
        document.OnClick("state_prev", () => StepState(-1));
        document.OnClick("state_next", () => StepState(1));
        document.OnClick("reload_btn", Engine.RequestReload);
    }

    private void UpdateHud(UiDocument document, IReadOnlyList<GameObject> objects)
    {
        var frameTimeMs = _smoothedFrameTime * 1000.0;
        var fps = _smoothedFrameTime > 0.0 ? 1.0 / _smoothedFrameTime : 0.0;
        document.SetText("stats", string.Format(CultureInfo.InvariantCulture,
            "FPS {0:0.0} | {1:0.00} ms", fps, frameTimeMs));

        var camera = Camera.GetPosition();
        document.SetText("coords", string.Format(CultureInfo.InvariantCulture,
            "Camera X {0:0.00} Y {1:0.00} Z {2:0.00}", camera.X, camera.Y, camera.Z));
        document.SetText("objects", string.Format(CultureInfo.InvariantCulture,
            "Objects {0}", objects.Count));
        document.SetText("hint", "[F1] Debug UI  [F2] Profiler");
    }

    private void UpdateProfiler(UiDocument document, float dt)
    {
        if (!_profilerOpen)
            return;
        if (float.IsFinite(dt) && dt > 0f)
            _profilerRefreshTimer += dt;
        if (_profilerRefreshTimer < ProfilerRefreshInterval)
            return;
        _profilerRefreshTimer = 0;

        var stats = Profiler.GetFrameStats();
        document.SetText("prof_frame", string.Format(CultureInfo.InvariantCulture,
            "Frame {0:0.00} / {1:0.00} / {2:0.00} ms (last / avg / max)",
            stats.LastMs, stats.AvgMs, stats.MaxMs));

        var sections = Profiler.GetSections()
            .OrderByDescending(section => section.AvgMs)
            .ThenByDescending(section => section.LastMs)
            .ThenBy(section => section.Name, StringComparer.Ordinal)
            .ToArray();
        var visible = Math.Min(sections.Length, MaxProfilerRows);
        for (var row = 0; row < MaxProfilerRows; ++row)
        {
            var show = row < visible;
            document.SetVisible($"prof_row_{row}", show);
            if (!show)
                continue;
            var section = sections[row];
            document.SetText($"prof_name_{row}", Truncate(section.Name, 28));
            document.SetText($"prof_values_{row}", string.Format(CultureInfo.InvariantCulture,
                "{0:0.00} / {1:0.00} / {2:0.00}  x{3}",
                section.LastMs, section.AvgMs, section.MaxMs, section.Calls));
        }

        var more = sections.Length - visible;
        document.SetVisible("prof_more", more > 0);
        if (more > 0)
            document.SetText("prof_more", string.Format(CultureInfo.InvariantCulture, "... +{0} more", more));
    }

    private void UpdatePanel(UiDocument document, IReadOnlyList<GameObject> objects)
    {
        UpdateMounts(document);
        UpdateObjectList(document, objects);
        UpdateObjectInspector(document, objects);
    }

    private static void UpdateMounts(UiDocument document)
    {
        var installed = Mounts.List().Where(mount => mount.Installed).ToArray();
        document.SetVisible("mounts_empty", installed.Length == 0);
        for (var index = 0; index < MaxMountRows; ++index)
        {
            var visible = index < installed.Length;
            document.SetVisible($"mount_row_{index}", visible);
            if (!visible)
                continue;

            var mount = installed[index];
            var title = string.IsNullOrEmpty(mount.Title) ? mount.Id : $"{mount.Title} [{mount.Id}]";
            if (mount.Required)
                title += " (base)";
            document.SetText($"mount_label_{index}", title);
            document.SetText($"mount_btn_{index}", mount.Mounted ? "Disable" : "Enable");
            document.SetVisible($"mount_btn_{index}", !mount.Required);
        }
    }

    private void UpdateObjectList(UiDocument document, IReadOnlyList<GameObject> objects)
    {
        var pageCount = Math.Max(1, (objects.Count + ObjectsPerPage - 1) / ObjectsPerPage);
        _objectPage = Math.Clamp(_objectPage, 0, pageCount - 1);
        document.SetText("page_info", string.Format(CultureInfo.InvariantCulture,
            "Page {0}/{1} ({2})", _objectPage + 1, pageCount, objects.Count));

        var first = _objectPage * ObjectsPerPage;
        for (var row = 0; row < ObjectsPerPage; ++row)
        {
            var index = first + row;
            var visible = index < objects.Count;
            document.SetVisible($"obj_row_{row}", visible);
            if (!visible)
                continue;

            var candidate = objects[index];
            var name = candidate.Name;
            if (string.IsNullOrEmpty(name) || name == "0000000000000000")
                name = "(unnamed)";
            var marker = index == _selectedObjectIndex ? "> " : "  ";
            document.SetText($"obj_label_{row}", string.Format(CultureInfo.InvariantCulture,
                "{0}{1}: {2} [{3}]", marker, index, Truncate(name, 36), candidate.MeshCount));
        }
    }

    private void UpdateObjectInspector(UiDocument document, IReadOnlyList<GameObject> objects)
    {
        var selected = SelectedObject(objects);
        if (selected is null)
        {
            document.SetText("object_name", "-");
            document.SetText("object_meshes", "0");
            document.SetText("object_pos", "0.00, 0.00, 0.00");
            document.SetText("object_rot", "0.00, 0.00, 0.00, 1.00");
            document.SetText("object_state", "No objects");
            document.SetText("object_states", "0 states");
            document.SetVisible("state_prev", false);
            document.SetVisible("state_next", false);
            return;
        }

        if (selected.Handle != _trackedObjectHandle)
        {
            _trackedObjectHandle = selected.Handle;
            ResetStateCursor();
        }

        var states = selected.Animator.GetStates();
        document.SetText("object_name", Truncate(selected.Name, 48));
        document.SetText("object_meshes", selected.MeshCount.ToString(CultureInfo.InvariantCulture));

        var position = selected.Transform.Position;
        document.SetText("object_pos", string.Format(CultureInfo.InvariantCulture,
            "{0:0.00}, {1:0.00}, {2:0.00}", position.X, position.Y, position.Z));
        var rotation = selected.Transform.Rotation;
        document.SetText("object_rot", string.Format(CultureInfo.InvariantCulture,
            "{0:0.00}, {1:0.00}, {2:0.00}, {3:0.00}",
            rotation.X, rotation.Y, rotation.Z, rotation.W));

        string stateText;
        if (states.Count == 0)
        {
            stateText = "No states";
            ResetStateCursor();
        }
        else if (_hasPlayedState)
        {
            var stateName = selected.Animator.GetStateName(_lastPlayedState);
            stateText = string.IsNullOrEmpty(stateName)
                ? string.Format(CultureInfo.InvariantCulture,
                    "0x{0:X16} ({1}/{2})", _lastPlayedState, _lastPlayedStateIndex + 1, states.Count)
                : string.Format(CultureInfo.InvariantCulture,
                    "{0} ({1}/{2})", Truncate(stateName, 32), _lastPlayedStateIndex + 1, states.Count);
        }
        else
        {
            stateText = string.Format(CultureInfo.InvariantCulture, "{0} states", states.Count);
        }
        document.SetText("object_state", stateText);
        document.SetText("object_states", string.Format(CultureInfo.InvariantCulture,
            "{0} states", states.Count));
        document.SetVisible("state_prev", states.Count > 0);
        document.SetVisible("state_next", states.Count > 0);
    }

    private GameObject? SelectedObject(IReadOnlyList<GameObject> objects)
    {
        if (objects.Count == 0)
        {
            _selectedObjectIndex = 0;
            _objectSelectionInitialized = false;
            _trackedObjectHandle = 0;
            return null;
        }
        if (!_objectSelectionInitialized)
        {
            _selectedObjectIndex = FindVisibleObjectIndex(objects, 0);
            _objectPage = _selectedObjectIndex / ObjectsPerPage;
            _objectSelectionInitialized = true;
        }
        _selectedObjectIndex = Math.Clamp(_selectedObjectIndex, 0, objects.Count - 1);
        return objects[_selectedObjectIndex];
    }

    private static int FindVisibleObjectIndex(IReadOnlyList<GameObject> objects, int start)
    {
        for (var offset = 0; offset < objects.Count; ++offset)
        {
            var index = (start + offset) % objects.Count;
            var candidate = objects[index];
            var name = candidate.Name;
            if (candidate.MeshCount > 0 || (!string.IsNullOrEmpty(name) && name != "0000000000000000"))
                return index;
        }
        return start % objects.Count;
    }

    private void SelectObjectOnPage(int row)
    {
        var objects = Scene.FindAll();
        var index = _objectPage * ObjectsPerPage + row;
        if (index < 0 || index >= objects.Count)
            return;
        _selectedObjectIndex = index;
        _objectSelectionInitialized = true;
        ResetStateCursor();
        _trackedObjectHandle = 0;
    }

    private void ChangePage(int delta)
    {
        var objects = Scene.FindAll();
        var pageCount = Math.Max(1, (objects.Count + ObjectsPerPage - 1) / ObjectsPerPage);
        _objectPage = Math.Clamp(_objectPage + delta, 0, pageCount - 1);
    }

    private void ToggleMount(int index)
    {
        var installed = Mounts.List().Where(mount => mount.Installed).ToArray();
        if (index < 0 || index >= installed.Length)
            return;

        var mount = installed[index];
        if (mount.Required)
            return;
        if (mount.Mounted)
            Mounts.Disable(mount.Id);
        else
            Mounts.Enable(mount.Id);
    }

    private void StepState(int delta)
    {
        var selected = SelectedObject(Scene.FindAll());
        if (selected is null)
            return;

        var states = selected.Animator.GetStates();
        if (states.Count == 0)
        {
            ResetStateCursor();
            return;
        }

        int index;
        if (_hasPlayedState)
            index = (_lastPlayedStateIndex + delta + states.Count) % states.Count;
        else
            index = delta < 0 ? states.Count - 1 : 0;
        if (!selected.Animator.PlayState(states[index]))
            return;
        _lastPlayedStateIndex = index;
        _lastPlayedState = states[index];
        _hasPlayedState = true;
    }

    private void ResetStateCursor()
    {
        _lastPlayedStateIndex = -1;
        _lastPlayedState = 0;
        _hasPlayedState = false;
    }

    private static string Truncate(string value, int maxLength) =>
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
