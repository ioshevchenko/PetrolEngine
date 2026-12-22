using System.Globalization;
using System.Text;
using Petrol;

namespace Petrol.DebugOverlay;

internal sealed class SceneInspectorPanel
{
    private enum FilterMode
    {
        All,
        Meshes,
        Animated,
    }

    private const float RefreshInterval = 0.1f;
    private const int ObjectsPerPage = 24;
    private const int MaxExpandedNodes = 48;
    private const int MaxDisplayedStates = 32;
    private const int MaxDisplayedRedirects = 18;
    private const int MaxDisplayedVars = 16;

    private readonly UiDocument _document;
    private readonly List<ulong> _treeTokens = new();
    private readonly List<ulong> _stateRowTokens = new();
    private readonly List<ulong> _redirectTokens = new();
    private readonly List<ulong> _varTokens = new();
    private readonly List<ulong> _componentTokens = new();
    private readonly List<GameObject> _filtered = new();
    private readonly HashSet<ulong> _expandedHandles = new();

    private float _elapsed = RefreshInterval;
    private float _nudgeStep = 10f;
    private string _searchQuery = string.Empty;
    private FilterMode _filterMode = FilterMode.All;
    private int _page;
    private bool _nodesNamedOnly;
    private ulong _selectedHandle;
    private ulong _posSyncedHandle;
    private bool _selectionInitialized;
    private int _lastPlayedStateIndex = -1;
    private bool _hasPlayedState;

    private bool _transformOpen = true;
    private bool _rendererOpen = true;
    private bool _animatorOpen = true;

    private string? _lastPageInfo;
    private string? _lastObjectsRml;
    private bool? _lastHasSelection;
    private string? _lastHandleText;
    private string? _lastName;
    private bool? _lastVisible;
    private string? _lastMeshes;
    private string? _lastNodesCount;
    private string? _lastPos;
    private string? _lastRot;
    private bool? _lastRendererVisible;
    private bool? _lastAnimatorVisible;
    private string? _lastStatesTitle;
    private string? _lastAnimToggleText;
    private string? _lastSegmentsRml;
    private string? _lastRedirectsRml;
    private string? _lastVarsTitle;
    private string? _lastVarsRml;
    private string? _lastStatesRml;
    private bool? _lastStateButtonsVisible;
    private string? _lastComponentsRml;

    public SceneInspectorPanel(UiDocument document)
    {
        _document = document;
        _document.OnClick("search_clear", ClearSearch);
        _document.OnClick("filter_all", () => SetFilter(FilterMode.All));
        _document.OnClick("filter_meshes", () => SetFilter(FilterMode.Meshes));
        _document.OnClick("filter_animated", () => SetFilter(FilterMode.Animated));
        _document.OnClick("nodes_named", ToggleNodesNamedOnly);
        _document.OnClick("page_prev", () => ChangePage(-1));
        _document.OnClick("page_next", () => ChangePage(1));

        _document.OnClick("act_focus", FocusSelected);
        _document.OnClick("act_visible", ToggleSelectedVisible);
        _document.OnClick("act_destroy", DestroySelected);

        _document.OnClick("toggle_transform", () => ToggleFold(ref _transformOpen, "fold_transform", "body_transform"));
        _document.OnClick("toggle_renderer", () => ToggleFold(ref _rendererOpen, "fold_renderer", "body_renderer"));
        _document.OnClick("toggle_animator", () => ToggleFold(ref _animatorOpen, "fold_animator", "body_animator"));

        _document.OnClick("step_1", () => SetNudgeStep(1f));
        _document.OnClick("step_10", () => SetNudgeStep(10f));
        _document.OnClick("step_50", () => SetNudgeStep(50f));
        _document.OnClick("step_100", () => SetNudgeStep(100f));

        _document.OnClick("pos_apply", ApplyEditedPosition);
        _document.OnClick("pos_x_m", () => NudgePosition(-_nudgeStep, 0f, 0f));
        _document.OnClick("pos_x_p", () => NudgePosition(_nudgeStep, 0f, 0f));
        _document.OnClick("pos_y_m", () => NudgePosition(0f, -_nudgeStep, 0f));
        _document.OnClick("pos_y_p", () => NudgePosition(0f, _nudgeStep, 0f));
        _document.OnClick("pos_z_m", () => NudgePosition(0f, 0f, -_nudgeStep));
        _document.OnClick("pos_z_p", () => NudgePosition(0f, 0f, _nudgeStep));

        _document.OnClick("anim_toggle", ToggleAnimatorEnabled);
        _document.OnClick("anim_stop", StopAnimator);
        _document.OnClick("anim_redirect_go", PlayTypedRedirect);
        _document.OnClick("state_prev", () => StepState(-1));
        _document.OnClick("state_next", () => StepState(1));
    }

    public void Invalidate()
    {
        _elapsed = RefreshInterval;
    }

    public void Update(float dt, IReadOnlyList<GameObject> objects)
    {
        _elapsed += Math.Max(0f, dt);
        if (_elapsed < RefreshInterval)
            return;
        _elapsed = 0f;

        var currentSearch = _document.GetValue("scene_search").Trim();
        if (!string.Equals(currentSearch, _searchQuery, StringComparison.Ordinal))
        {
            _searchQuery = currentSearch;
            _page = 0;
        }

        BuildFilteredList(objects);
        var selected = ResolveSelected(objects);
        UpdateHierarchyTree();
        UpdateInspector(selected);
    }

    public void Detach()
    {
        ClearTokens(_treeTokens);
        ClearTokens(_stateRowTokens);
        ClearTokens(_redirectTokens);
        ClearTokens(_varTokens);
        ClearTokens(_componentTokens);
    }

    private void BuildFilteredList(IReadOnlyList<GameObject> objects)
    {
        _filtered.Clear();
        var hasQuery = !string.IsNullOrEmpty(_searchQuery);
        for (var i = 0; i < objects.Count; ++i)
        {
            var obj = objects[i];
            if (_filterMode == FilterMode.Meshes && obj.MeshCount <= 0)
                continue;
            if (_filterMode == FilterMode.Animated && obj.Animator.GetStates().Count == 0)
                continue;
            if (hasQuery && !obj.Name.Contains(_searchQuery, StringComparison.OrdinalIgnoreCase))
                continue;
            _filtered.Add(obj);
        }
    }

    private GameObject? ResolveSelected(IReadOnlyList<GameObject> allObjects)
    {
        if (allObjects.Count == 0)
        {
            _selectedHandle = 0;
            _posSyncedHandle = 0;
            _selectionInitialized = false;
            ResetStateCursor();
            return null;
        }

        if (_selectedHandle != 0)
        {
            for (var i = 0; i < allObjects.Count; ++i)
            {
                if (allObjects[i].Handle == _selectedHandle)
                    return allObjects[i];
            }
            _selectedHandle = 0;
            _posSyncedHandle = 0;
            ResetStateCursor();
        }

        if (!_selectionInitialized && _filtered.Count > 0)
        {
            var pick = _filtered[0];
            for (var i = 0; i < _filtered.Count; ++i)
            {
                var candidate = _filtered[i];
                if (candidate.MeshCount > 0 ||
                    (!string.IsNullOrEmpty(candidate.Name) && candidate.Name != "0000000000000000"))
                {
                    pick = candidate;
                    break;
                }
            }
            _selectedHandle = pick.Handle;
            _selectionInitialized = true;
            return pick;
        }

        return null;
    }

    private void UpdateHierarchyTree()
    {
        var pageCount = Math.Max(1, (_filtered.Count + ObjectsPerPage - 1) / ObjectsPerPage);
        _page = Math.Clamp(_page, 0, pageCount - 1);
        var pageInfo = string.Format(
            CultureInfo.InvariantCulture,
            "{0}/{1} ({2})",
            _page + 1,
            pageCount,
            _filtered.Count);
        SetTextIfChanged("page_info", pageInfo, ref _lastPageInfo);

        var start = _page * ObjectsPerPage;
        var count = Math.Clamp(_filtered.Count - start, 0, ObjectsPerPage);
        var builder = new StringBuilder(Math.Max(1, count) * 180);
        var nodeBindings = new List<(string ElementId, ulong Handle, string NodeName, bool NextVisible)>();

        if (count == 0)
        {
            builder.Append("<div class=\"empty-note\">No matching objects</div>");
        }
        else
        {
            var nodeRowIndex = 0;
            for (var row = 0; row < count; ++row)
            {
                var obj = _filtered[start + row];
                var selected = obj.Handle == _selectedHandle;
                var visible = obj.Visible;
                var expanded = _expandedHandles.Contains(obj.Handle);
                var name = string.IsNullOrEmpty(obj.Name) ? "<unnamed>" : obj.Name;
                var cls = selected
                    ? "tree-row selected"
                    : visible ? "tree-row" : "tree-row hidden-obj";
                var label = string.Format(
                    CultureInfo.InvariantCulture,
                    "{0}{1} [{2}]",
                    visible ? string.Empty : "[H] ",
                    DebugOverlay.Truncate(name, 31),
                    obj.MeshCount);
                var idx = row.ToString(CultureInfo.InvariantCulture);

                builder.Append("<div class=\"")
                    .Append(cls)
                    .Append("\"><span id=\"obj_exp_")
                    .Append(idx)
                    .Append("\" class=\"tree-exp\">")
                    .Append(expanded ? "v" : "&gt;")
                    .Append("</span><span id=\"obj_row_")
                    .Append(idx)
                    .Append("\" class=\"tree-lbl\">")
                    .Append(UI.EscapeRml(label))
                    .Append("</span></div>");

                if (!expanded)
                    continue;

                var nodes = obj.GetNodes();
                var emitted = 0;
                var totalMatching = 0;
                for (var n = 0; n < nodes.Count; ++n)
                {
                    var node = nodes[n];
                    if (_nodesNamedOnly && IsHexHash(node.Name))
                        continue;
                    ++totalMatching;
                    if (emitted >= MaxExpandedNodes)
                        continue;

                    var elemId = "tnode_" + nodeRowIndex.ToString(CultureInfo.InvariantCulture);
                    ++nodeRowIndex;
                    ++emitted;

                    var indent = new string(' ', (Math.Min(node.Depth, 5) + 1) * 2);
                    var marker = node.Visible ? "[V] " : "[ ] ";
                    var nName = string.IsNullOrEmpty(node.Name) ? "<node>" : node.Name;
                    var nodeLabel = indent + marker + DebugOverlay.Truncate(nName, 30);

                    builder.Append("<div id=\"")
                        .Append(elemId)
                        .Append("\" class=\"")
                        .Append(node.Visible ? "node-tree-row" : "node-tree-row node-hidden")
                        .Append("\">")
                        .Append(UI.EscapeRml(nodeLabel))
                        .Append("</div>");

                    if (!string.IsNullOrEmpty(node.Name))
                        nodeBindings.Add((elemId, obj.Handle, node.Name, !node.Visible));
                }

                if (totalMatching == 0)
                {
                    builder.Append("<div class=\"node-tree-row node-hidden\">  (no nodes)</div>");
                }
                else if (totalMatching > emitted)
                {
                    builder.Append("<div class=\"node-tree-row node-hidden\">  ... +")
                        .Append((totalMatching - emitted).ToString(CultureInfo.InvariantCulture))
                        .Append(" more</div>");
                }
            }
        }

        var listRml = builder.ToString();
        if (string.Equals(_lastObjectsRml, listRml, StringComparison.Ordinal))
            return;

        ClearTokens(_treeTokens);
        _lastObjectsRml = listRml;
        _document.SetInnerRml("objects_list", listRml);

        for (var row = 0; row < count; ++row)
        {
            var handle = _filtered[start + row].Handle;
            var idx = row.ToString(CultureInfo.InvariantCulture);
            var tExp = _document.OnClick("obj_exp_" + idx, () => ToggleExpand(handle));
            if (tExp != 0) _treeTokens.Add(tExp);
            var tSel = _document.OnClick("obj_row_" + idx, () => SelectByHandle(handle));
            if (tSel != 0) _treeTokens.Add(tSel);
        }

        foreach (var binding in nodeBindings)
        {
            var h = binding.Handle;
            var nm = binding.NodeName;
            var vis = binding.NextVisible;
            var tok = _document.OnClick(binding.ElementId, () => ToggleNode(h, nm, vis));
            if (tok != 0) _treeTokens.Add(tok);
        }
    }

    private void UpdateInspector(GameObject? selected)
    {
        var hasSelection = selected is not null;
        if (_lastHasSelection != hasSelection)
        {
            _lastHasSelection = hasSelection;
            _document.SetVisible("insp_empty", !hasSelection);
            _document.SetVisible("insp_body", hasSelection);
        }

        if (selected is null)
        {
            SetTextIfChanged("object_handle", "--", ref _lastHandleText);
            return;
        }

        var handleText = string.Format(CultureInfo.InvariantCulture, "#{0}", selected.Handle);
        SetTextIfChanged("object_handle", handleText, ref _lastHandleText);
        SetTextIfChanged(
            "object_name",
            string.IsNullOrEmpty(selected.Name) ? "<unnamed>" : DebugOverlay.Truncate(selected.Name, 36),
            ref _lastName);

        var isVisible = selected.Visible;
        if (_lastVisible != isVisible)
        {
            _lastVisible = isVisible;
            _document.SetText("act_visible", isVisible ? "V" : " ");
            _document.SetClass("act_visible", "off", !isVisible);
        }

        // Component 1: Transform
        var pos = selected.Transform.Position;
        var posText = string.Format(
            CultureInfo.InvariantCulture,
            "{0:0.00}, {1:0.00}, {2:0.00}",
            pos.X,
            pos.Y,
            pos.Z);
        SetTextIfChanged("object_pos", posText, ref _lastPos);

        if (_posSyncedHandle != selected.Handle)
        {
            _posSyncedHandle = selected.Handle;
            SyncPositionInputs(pos);
        }

        var rot = selected.Transform.Rotation;
        var rotText = string.Format(
            CultureInfo.InvariantCulture,
            "{0:0.00}, {1:0.00}, {2:0.00}, {3:0.00}",
            rot.X,
            rot.Y,
            rot.Z,
            rot.W);
        SetTextIfChanged("object_rot", rotText, ref _lastRot);

        // Component 2: Mesh Renderer (only visible when object has meshes or nodes)
        var meshCount = selected.MeshCount;
        var nodeCount = selected.GetNodes().Count;
        var showRenderer = meshCount > 0 || nodeCount > 0;
        if (_lastRendererVisible != showRenderer)
        {
            _lastRendererVisible = showRenderer;
            _document.SetClass("comp_renderer", "collapsed", !showRenderer);
        }
        if (showRenderer)
        {
            SetTextIfChanged("object_meshes", meshCount.ToString(CultureInfo.InvariantCulture), ref _lastMeshes);
            SetTextIfChanged("object_nodes_count", nodeCount.ToString(CultureInfo.InvariantCulture), ref _lastNodesCount);
        }

        // Component 3: Animator (only visible when object has animator data)
        UpdateAnimatorCard(selected);

        // Component 4: Managed C# components and [Property] fields
        UpdateComponentsCard(selected);
    }

    private void UpdateComponentsCard(GameObject selected)
    {
        var components = selected.GetComponents<Component>();
        var builder = new StringBuilder(Math.Max(1, components.Count) * 160);
        if (components.Count == 0)
        {
            builder.Append("<div class=\"empty-note\">No C# components</div>");
        }
        else
        {
            for (var ci = 0; ci < components.Count; ++ci)
            {
                var component = components[ci];
                var typeName = string.IsNullOrEmpty(component.TypeId)
                    ? "Component"
                    : component.TypeId;
                var cIdx = ci.ToString(CultureInfo.InvariantCulture);
                builder.Append("<div class=\"prop-row\"><span class=\"prop-key\">")
                    .Append(UI.EscapeRml(DebugOverlay.Truncate(typeName, 28)))
                    .Append("</span><span id=\"comp_en_")
                    .Append(cIdx)
                    .Append("\" class=\"")
                    .Append(component.Enabled ? "btn-mini active" : "btn-mini")
                    .Append("\">")
                    .Append(component.Enabled ? "Enabled" : "Disabled")
                    .Append("</span></div>");

                var props = component.Properties;
                for (var pi = 0; pi < props.Count; ++pi)
                {
                    var prop = props[pi];
                    var pIdx = pi.ToString(CultureInfo.InvariantCulture);
                    builder.Append("<div class=\"prop-row\"><span class=\"prop-key\">")
                        .Append(UI.EscapeRml(DebugOverlay.Truncate(prop.Name, 22)))
                        .Append("</span>");
                    switch (prop.Kind)
                    {
                    case ComponentPropertyKind.Bool:
                        builder.Append("<span id=\"cprop_bool_")
                            .Append(cIdx).Append('_').Append(pIdx)
                            .Append("\" class=\"btn-mini\">")
                            .Append(prop.FormatValue())
                            .Append("</span>");
                        break;
                    case ComponentPropertyKind.Int:
                    case ComponentPropertyKind.Long:
                    case ComponentPropertyKind.Float:
                    case ComponentPropertyKind.String:
                        builder.Append("<input type=\"text\" id=\"cprop_in_")
                            .Append(cIdx).Append('_').Append(pIdx)
                            .Append("\" class=\"num-input\" value=\"")
                            .Append(UI.EscapeRml(prop.FormatValue()))
                            .Append("\"/><span id=\"cprop_set_")
                            .Append(cIdx).Append('_').Append(pIdx)
                            .Append("\" class=\"btn-mini\">Set</span>");
                        break;
                    default:
                        builder.Append("<span class=\"prop-val\">")
                            .Append(UI.EscapeRml(prop.FormatValue()))
                            .Append("</span>");
                        break;
                    }
                    builder.Append("</div>");
                }
            }
        }

        var rml = builder.ToString();
        if (string.Equals(_lastComponentsRml, rml, StringComparison.Ordinal))
            return;
        ClearTokens(_componentTokens);
        _lastComponentsRml = rml;
        _document.SetInnerRml("components_list", rml);

        for (var ci = 0; ci < components.Count; ++ci)
        {
            var component = components[ci];
            var cIdx = ci.ToString(CultureInfo.InvariantCulture);
            var enabledToken = _document.OnClick("comp_en_" + cIdx, () =>
            {
                component.Enabled = !component.Enabled;
                Invalidate();
            });
            if (enabledToken != 0) _componentTokens.Add(enabledToken);

            var props = component.Properties;
            for (var pi = 0; pi < props.Count; ++pi)
            {
                var prop = props[pi];
                var pIdx = pi.ToString(CultureInfo.InvariantCulture);
                if (prop.Kind == ComponentPropertyKind.Bool)
                {
                    var boolToken = _document.OnClick("cprop_bool_" + cIdx + "_" + pIdx, () =>
                    {
                        prop.TryToggleBool();
                        Invalidate();
                    });
                    if (boolToken != 0) _componentTokens.Add(boolToken);
                }
                else if (prop.Kind is ComponentPropertyKind.Int or ComponentPropertyKind.Long
                         or ComponentPropertyKind.Float or ComponentPropertyKind.String)
                {
                    var setToken = _document.OnClick("cprop_set_" + cIdx + "_" + pIdx, () =>
                    {
                        var text = _document.GetValue("cprop_in_" + cIdx + "_" + pIdx);
                        if (prop.TrySetFromString(text)) Invalidate();
                    });
                    if (setToken != 0) _componentTokens.Add(setToken);
                }
            }
        }
    }

    private void UpdateAnimatorCard(GameObject selected)
    {
        var animator = selected.Animator;
        var states = animator.GetStates();
        var segments = animator.GetActiveSegments();
        var redirects = animator.GetRedirects();
        var globals = animator.GetGlobals();

        var hasAnimator = states.Count > 0 || segments.Count > 0 || globals.Count > 0 || redirects.Count > 0;
        if (_lastAnimatorVisible != hasAnimator)
        {
            _lastAnimatorVisible = hasAnimator;
            _document.SetClass("comp_animator", "collapsed", !hasAnimator);
        }
        if (!hasAnimator)
            return;

        var title = string.Format(CultureInfo.InvariantCulture, "Animator ({0})", states.Count);
        SetTextIfChanged("states_title", title, ref _lastStatesTitle);
        SetTextIfChanged("anim_toggle", animator.Enabled ? "Pause" : "Resume", ref _lastAnimToggleText);

        var hasStates = states.Count > 0;
        if (_lastStateButtonsVisible != hasStates)
        {
            _lastStateButtonsVisible = hasStates;
            _document.SetVisible("state_prev", hasStates);
            _document.SetVisible("state_next", hasStates);
        }

        var segBuilder = new StringBuilder(Math.Max(1, segments.Count) * 96);
        var activeHashes = new HashSet<ulong>();
        if (segments.Count == 0)
        {
            segBuilder.Append("<div class=\"empty-note\">No active segments</div>");
        }
        else
        {
            for (var i = 0; i < segments.Count; ++i)
            {
                var seg = segments[i];
                activeHashes.Add(seg.StateHash);
                var segLine = string.Format(
                    CultureInfo.InvariantCulture,
                    "{0}: {1}  {2:0.00}s x{3:0.0}{4}",
                    DebugOverlay.Truncate(seg.SegmentName, 12),
                    DebugOverlay.Truncate(seg.StateName, 22),
                    seg.Elapsed,
                    seg.Speed,
                    seg.Looping ? " [L]" : string.Empty);
                segBuilder.Append("<div class=\"seg-row\">")
                    .Append(UI.EscapeRml(segLine))
                    .Append("</div>");
            }
        }
        var segRml = segBuilder.ToString();
        if (!string.Equals(_lastSegmentsRml, segRml, StringComparison.Ordinal))
        {
            _lastSegmentsRml = segRml;
            _document.SetInnerRml("anim_segments", segRml);
        }

        var redirCount = Math.Min(MaxDisplayedRedirects, redirects.Count);
        var redirBuilder = new StringBuilder(Math.Max(1, redirCount) * 64);
        for (var i = 0; i < redirCount; ++i)
        {
            redirBuilder.Append("<span id=\"redir_")
                .Append(i.ToString(CultureInfo.InvariantCulture))
                .Append("\" class=\"redir-chip\">")
                .Append(UI.EscapeRml(DebugOverlay.Truncate(redirects[i], 20)))
                .Append("</span>");
        }
        var redirRml = redirBuilder.ToString();
        if (!string.Equals(_lastRedirectsRml, redirRml, StringComparison.Ordinal))
        {
            ClearTokens(_redirectTokens);
            _lastRedirectsRml = redirRml;
            _document.SetInnerRml("redirects_list", redirRml);
            var targetHandle = selected.Handle;
            for (var i = 0; i < redirCount; ++i)
            {
                var redirName = redirects[i];
                var token = _document.OnClick(
                    "redir_" + i.ToString(CultureInfo.InvariantCulture),
                    () => TriggerRedirect(targetHandle, redirName));
                if (token != 0)
                    _redirectTokens.Add(token);
            }
        }

        var varsTitle = string.Format(CultureInfo.InvariantCulture, "Vars ({0})", globals.Count);
        SetTextIfChanged("vars_title", varsTitle, ref _lastVarsTitle);
        var varCount = Math.Min(MaxDisplayedVars, globals.Count);
        var varBuilder = new StringBuilder(Math.Max(1, varCount) * 120);
        if (varCount == 0)
        {
            varBuilder.Append("<div class=\"empty-note\">No animator vars</div>");
        }
        else
        {
            for (var i = 0; i < varCount; ++i)
            {
                var v = globals[i];
                var idx = i.ToString(CultureInfo.InvariantCulture);
                varBuilder.Append("<div class=\"var-row\"><span class=\"var-name\">")
                    .Append(UI.EscapeRml(DebugOverlay.Truncate(v.Name, 24)))
                    .Append("</span><span class=\"var-val\">")
                    .Append(v.Value.ToString("0.00", CultureInfo.InvariantCulture))
                    .Append("</span><span id=\"var_0_")
                    .Append(idx)
                    .Append("\" class=\"btn-mini\">0</span><span id=\"var_1_")
                    .Append(idx)
                    .Append("\" class=\"btn-mini\">1</span></div>");
            }
        }
        var varRml = varBuilder.ToString();
        if (!string.Equals(_lastVarsRml, varRml, StringComparison.Ordinal))
        {
            ClearTokens(_varTokens);
            _lastVarsRml = varRml;
            _document.SetInnerRml("vars_list", varRml);
            var targetHandle = selected.Handle;
            for (var i = 0; i < varCount; ++i)
            {
                var varName = globals[i].Name;
                var idx = i.ToString(CultureInfo.InvariantCulture);
                var t0 = _document.OnClick("var_0_" + idx, () => SetAnimatorVar(targetHandle, varName, 0f));
                if (t0 != 0) _varTokens.Add(t0);
                var t1 = _document.OnClick("var_1_" + idx, () => SetAnimatorVar(targetHandle, varName, 1f));
                if (t1 != 0) _varTokens.Add(t1);
            }
        }

        var stateCount = Math.Min(MaxDisplayedStates, states.Count);
        var stateBuilder = new StringBuilder(Math.Max(1, stateCount) * 96);
        if (stateCount == 0)
        {
            stateBuilder.Append("<div class=\"empty-note\">No states</div>");
        }
        else
        {
            for (var i = 0; i < stateCount; ++i)
            {
                var hash = states[i];
                var stateName = animator.GetStateName(hash);
                var label = string.IsNullOrEmpty(stateName)
                    ? string.Format(CultureInfo.InvariantCulture, "0x{0:X16}", hash)
                    : DebugOverlay.Truncate(stateName, 36);
                var isSelected = activeHashes.Contains(hash);
                stateBuilder.Append("<div id=\"state_row_")
                    .Append(i.ToString(CultureInfo.InvariantCulture))
                    .Append("\" class=\"")
                    .Append(isSelected ? "state-row selected" : "state-row")
                    .Append("\">")
                    .Append(UI.EscapeRml(label))
                    .Append("</div>");
            }
            if (states.Count > stateCount)
            {
                stateBuilder.Append("<div class=\"empty-note\">... +")
                    .Append((states.Count - stateCount).ToString(CultureInfo.InvariantCulture))
                    .Append(" more (use &lt; / &gt;)</div>");
            }
        }

        var statesRml = stateBuilder.ToString();
        if (!string.Equals(_lastStatesRml, statesRml, StringComparison.Ordinal))
        {
            ClearTokens(_stateRowTokens);
            _lastStatesRml = statesRml;
            _document.SetInnerRml("states_list", statesRml);

            var targetHandle = selected.Handle;
            for (var i = 0; i < stateCount; ++i)
            {
                var capturedIndex = i;
                var capturedHash = states[i];
                var token = _document.OnClick(
                    "state_row_" + i.ToString(CultureInfo.InvariantCulture),
                    () => PlayState(targetHandle, capturedIndex, capturedHash));
                if (token != 0)
                    _stateRowTokens.Add(token);
            }
        }
    }

    private void ToggleFold(ref bool open, string arrowId, string bodyId)
    {
        open = !open;
        _document.SetText(arrowId, open ? "v" : ">");
        _document.SetClass(bodyId, "collapsed", !open);
    }

    private void ToggleExpand(ulong handle)
    {
        if (!_expandedHandles.Remove(handle))
            _expandedHandles.Add(handle);
        Invalidate();
    }

    private void SyncPositionInputs(Vec3 pos)
    {
        _document.SetValue("edit_pos_x", pos.X.ToString("0.00", CultureInfo.InvariantCulture));
        _document.SetValue("edit_pos_y", pos.Y.ToString("0.00", CultureInfo.InvariantCulture));
        _document.SetValue("edit_pos_z", pos.Z.ToString("0.00", CultureInfo.InvariantCulture));
    }

    private void ApplyEditedPosition()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        var cur = selected.Transform.Position;
        var x = TryParseFloat(_document.GetValue("edit_pos_x"), cur.X);
        var y = TryParseFloat(_document.GetValue("edit_pos_y"), cur.Y);
        var z = TryParseFloat(_document.GetValue("edit_pos_z"), cur.Z);
        var next = new Vec3(x, y, z);
        selected.Transform.Position = next;
        SyncPositionInputs(next);
        Invalidate();
    }

    private static float TryParseFloat(string text, float fallback) =>
        float.TryParse(text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed)
            ? parsed
            : fallback;

    private static bool IsHexHash(string value)
    {
        if (value.Length != 16)
            return false;
        for (var i = 0; i < value.Length; ++i)
        {
            var c = value[i];
            var isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!isHex)
                return false;
        }
        return true;
    }

    private void SelectByHandle(ulong handle)
    {
        _selectedHandle = handle;
        _posSyncedHandle = 0;
        _selectionInitialized = true;
        ResetStateCursor();
        Invalidate();
    }

    private void ClearSearch()
    {
        _searchQuery = string.Empty;
        _page = 0;
        _document.SetValue("scene_search", string.Empty);
        Invalidate();
    }

    private void SetFilter(FilterMode mode)
    {
        _filterMode = mode;
        _page = 0;
        _document.SetClass("filter_all", "active", mode == FilterMode.All);
        _document.SetClass("filter_meshes", "active", mode == FilterMode.Meshes);
        _document.SetClass("filter_animated", "active", mode == FilterMode.Animated);
        Invalidate();
    }

    private void ChangePage(int delta)
    {
        var pageCount = Math.Max(1, (_filtered.Count + ObjectsPerPage - 1) / ObjectsPerPage);
        _page = Math.Clamp(_page + delta, 0, pageCount - 1);
        Invalidate();
    }

    private void ToggleNodesNamedOnly()
    {
        _nodesNamedOnly = !_nodesNamedOnly;
        _document.SetClass("nodes_named", "active", _nodesNamedOnly);
        Invalidate();
    }

    private GameObject? FindCurrentSelected()
    {
        if (_selectedHandle == 0)
            return null;
        var all = Scene.FindAll();
        for (var i = 0; i < all.Count; ++i)
        {
            if (all[i].Handle == _selectedHandle)
                return all[i];
        }
        return null;
    }

    private void SetNudgeStep(float step)
    {
        _nudgeStep = step;
        _document.SetClass("step_1", "active", step == 1f);
        _document.SetClass("step_10", "active", step == 10f);
        _document.SetClass("step_50", "active", step == 50f);
        _document.SetClass("step_100", "active", step == 100f);
    }

    private void FocusSelected()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        var pos = selected.Transform.Position;
        Camera.SetTransform(new Vec3(pos.X, pos.Y - 150f, pos.Z + 60f), Quat.Identity);
    }

    private void ToggleSelectedVisible()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        selected.Visible = !selected.Visible;
        Invalidate();
    }

    private void DestroySelected()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        _expandedHandles.Remove(selected.Handle);
        selected.Destroy();
        _selectedHandle = 0;
        _posSyncedHandle = 0;
        ResetStateCursor();
        Invalidate();
    }

    private void NudgePosition(float dx, float dy, float dz)
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        var p = selected.Transform.Position;
        var next = new Vec3(p.X + dx, p.Y + dy, p.Z + dz);
        selected.Transform.Position = next;
        SyncPositionInputs(next);
        Invalidate();
    }

    private void ToggleNode(ulong handle, string nodeName, bool visible)
    {
        var all = Scene.FindAll();
        for (var i = 0; i < all.Count; ++i)
        {
            if (all[i].Handle == handle)
            {
                all[i].SetNodeVisible(nodeName, visible);
                break;
            }
        }
        Invalidate();
    }

    private void ToggleAnimatorEnabled()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        selected.Animator.Enabled = !selected.Animator.Enabled;
        Invalidate();
    }

    private void StopAnimator()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        selected.Animator.Stop();
        ResetStateCursor();
        Invalidate();
    }

    private void PlayTypedRedirect()
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;
        var redirect = _document.GetValue("anim_redirect").Trim();
        if (string.IsNullOrEmpty(redirect))
            return;
        selected.Animator.PlayRedirect(redirect);
        Invalidate();
    }

    private void TriggerRedirect(ulong handle, string redirect)
    {
        var selected = FindCurrentSelected();
        if (selected is null || selected.Handle != handle)
            return;
        selected.Animator.PlayRedirect(redirect);
        Invalidate();
    }

    private void SetAnimatorVar(ulong handle, string name, float value)
    {
        var selected = FindCurrentSelected();
        if (selected is null || selected.Handle != handle)
            return;
        selected.Animator.SetVar(name, value);
        Invalidate();
    }

    private void PlayState(ulong handle, int index, ulong hash)
    {
        var selected = FindCurrentSelected();
        if (selected is null || selected.Handle != handle)
            return;
        if (!selected.Animator.PlayState(hash))
            return;
        _lastPlayedStateIndex = index;
        _hasPlayedState = true;
        Invalidate();
    }

    private void StepState(int delta)
    {
        var selected = FindCurrentSelected();
        if (selected is null)
            return;

        var states = selected.Animator.GetStates();
        if (states.Count == 0)
        {
            ResetStateCursor();
            return;
        }

        var index = _hasPlayedState
            ? (_lastPlayedStateIndex + delta + states.Count) % states.Count
            : (delta < 0 ? states.Count - 1 : 0);
        if (!selected.Animator.PlayState(states[index]))
            return;

        _lastPlayedStateIndex = index;
        _hasPlayedState = true;
        Invalidate();
    }

    private void ResetStateCursor()
    {
        _lastPlayedStateIndex = -1;
        _hasPlayedState = false;
    }

    private void SetTextIfChanged(string elementId, string value, ref string? cache)
    {
        if (string.Equals(cache, value, StringComparison.Ordinal))
            return;
        cache = value;
        _document.SetText(elementId, value);
    }

    private void ClearTokens(List<ulong> tokens)
    {
        foreach (var token in tokens)
            _document.OffClick(token);
        tokens.Clear();
    }
}
