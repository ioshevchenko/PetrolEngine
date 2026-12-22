using System.Globalization;
using System.Linq;
using System.Text;
using Petrol;

namespace Petrol.DebugOverlay;

internal sealed class MountsPanel
{
    private const float RefreshInterval = 0.5f;

    private readonly UiDocument _document;
    private readonly List<ulong> _clickTokens = new();
    private float _elapsed = RefreshInterval;
    private string? _lastListRml;
    private SceneInstance? _activeMap;

    public MountsPanel(UiDocument document)
    {
        _document = document;
        _document.OnClick("map_load", LoadMapFromInput);
        _document.OnClick("map_unload", UnloadMap);
        _document.OnClick("map_teleport", TeleportToSpawn);
        _document.OnClick("map_interact", InteractWithScene);
    }

    public void Invalidate()
    {
        _elapsed = RefreshInterval;
    }

    public void Update(float dt)
    {
        _elapsed += Math.Max(0f, dt);
        if (_elapsed < RefreshInterval)
            return;
        _elapsed = 0f;

        var installed = Mounts.List().Where(mount => mount.Installed).ToArray();
        var builder = new StringBuilder(Math.Max(1, installed.Length) * 140);

        if (installed.Length == 0)
        {
            builder.Append("<div class=\"empty-note\">No installed mounts</div>");
        }
        else
        {
            for (var i = 0; i < installed.Length; ++i)
            {
                var mount = installed[i];
                var title = string.IsNullOrEmpty(mount.Title) ? mount.Id : mount.Title;
                var label = UI.EscapeRml(DebugOverlay.Truncate(title + " [" + mount.Id + "]", 36));
                var action = mount.Required ? "Required" : mount.Mounted ? "Disable" : "Enable";
                var buttonClass = mount.Required ? "btn disabled" : "btn";
                builder.Append("<div class=\"row\"><span class=\"row-label\">")
                    .Append(label)
                    .Append("</span><span id=\"mount_btn_")
                    .Append(i.ToString(CultureInfo.InvariantCulture))
                    .Append("\" class=\"")
                    .Append(buttonClass)
                    .Append("\">")
                    .Append(action)
                    .Append("</span></div>");
            }
        }

        var listRml = builder.ToString();
        if (string.Equals(_lastListRml, listRml, StringComparison.Ordinal))
            return;

        ClearClickTokens();
        _lastListRml = listRml;
        _document.SetInnerRml("mounts_list", listRml);

        for (var i = 0; i < installed.Length; ++i)
        {
            var mount = installed[i];
            if (mount.Required)
                continue;
            var mountId = mount.Id;
            var currentlyMounted = mount.Mounted;
            var token = _document.OnClick(
                "mount_btn_" + i.ToString(CultureInfo.InvariantCulture),
                () => ToggleMount(mountId, currentlyMounted));
            if (token != 0)
                _clickTokens.Add(token);
        }
    }

    public void Detach()
    {
        ClearClickTokens();
        if (_activeMap is not null)
        {
            if (_activeMap.IsAlive) _activeMap.Destroy();
            _activeMap = null;
        }
    }

    private void ToggleMount(string mountId, bool currentlyMounted)
    {
        if (currentlyMounted)
            Mounts.Disable(mountId);
        else
            Mounts.Enable(mountId);
        Invalidate();
    }

    private void SetMapStatus(string text)
    {
        _document.SetText("map_status", text);
    }

    private void LoadMapFromInput()
    {
        var uri = _document.GetValue("map_uri").Trim();
        if (string.IsNullOrEmpty(uri))
        {
            SetMapStatus("Enter a scene URI, for example mount://hl2/maps/d1_trainstation_05");
            return;
        }
        var mountId = ExtractMountId(uri);
        if (!string.IsNullOrEmpty(mountId) && !Mounts.IsMounted(mountId))
        {
            if (!Mounts.Enable(mountId))
            {
                SetMapStatus($"Could not enable mount '{mountId}'");
                return;
            }
        }
        UnloadMap(silent: true);
        try
        {
            _activeMap = Scene.Instantiate(uri);
        }
        catch (Exception error)
        {
            _activeMap = null;
            SetMapStatus("Load failed: " + error.Message);
            Engine.Log("MapsPanel: " + error);
            return;
        }
        if (_activeMap is null || !_activeMap.IsAlive)
        {
            _activeMap = null;
            SetMapStatus($"Scene.Instantiate('{uri}') returned null");
            return;
        }
        SetMapStatus($"Loaded {uri} ({_activeMap.Objects.Count} objects)");
    }

    private static string? ExtractMountId(string uri)
    {
        const string scheme = "mount://";
        if (!uri.StartsWith(scheme, StringComparison.OrdinalIgnoreCase))
            return null;
        var rest = uri[scheme.Length..];
        var slash = rest.IndexOf('/');
        if (slash <= 0) return null;
        return rest[..slash];
    }

    private void UnloadMap()
    {
        UnloadMap(silent: false);
    }

    private void UnloadMap(bool silent)
    {
        if (_activeMap is not null)
        {
            if (_activeMap.IsAlive) _activeMap.Destroy();
            _activeMap = null;
            if (!silent) SetMapStatus("Unloaded map");
        }
        else if (!silent)
        {
            SetMapStatus("No map loaded");
        }
    }

    private void TeleportToSpawn()
    {
        if (_activeMap is null || !_activeMap.IsAlive)
        {
            SetMapStatus("No map loaded");
            return;
        }
        const float eyeHeight = 64f * 2.54f;
        var position = new Vec3(0f, 0f, 0f);
        var found = false;
        foreach (var obj in _activeMap.Objects)
        {
            var spawn = obj.GetComponent<SceneSpawnPoint>();
            if (spawn is null) continue;
            position = spawn.Position;
            found = true;
            break;
        }
        if (!found)
        {
            foreach (var obj in _activeMap.Objects)
            {
                if (obj.Name == "info_player_start")
                {
                    position = obj.Transform.Position;
                    found = true;
                    break;
                }
            }
        }
        if (!found && _activeMap.Objects.Count > 0)
        {
            position = _activeMap.Objects[0].Transform.Position;
            found = true;
        }
        if (!found)
        {
            SetMapStatus("Map has no objects to teleport to");
            return;
        }
        var feet = new Vec3(position.X, position.Y, position.Z + 5f);
        var eye = new Vec3(position.X, position.Y, position.Z + eyeHeight);
        GameObject? player = null;
        foreach (var obj in Scene.FindAll())
        {
            if (!obj.IsAlive) continue;
            if (obj.Tags.Has("player") ||
                obj.Name.Contains("fps_mover", StringComparison.OrdinalIgnoreCase))
            {
                player = obj;
                break;
            }
        }
        if (player is not null)
            player.Transform.Position = feet;
        Camera.SetTransform(eye, Quat.Identity);
        SetMapStatus(player is not null
            ? $"Teleported player to {feet.X:0.0}, {feet.Y:0.0}, {feet.Z:0.0}"
            : $"Teleported camera to {eye.X:0.0}, {eye.Y:0.0}, {eye.Z:0.0}");
    }

    internal void InteractWithScene()
    {
        if (_activeMap is null || !_activeMap.IsAlive)
        {
            SetMapStatus("No map loaded");
            return;
        }
        var origin = Camera.GetPosition();
        var rotation = Camera.GetRotation();
        var forward = Rotate(rotation, new Vec3(0f, 1f, 0f));
        var hit = Scene.TryInteract(origin, forward, 200f);
        SetMapStatus(hit ? "Interacted (E) hit a target" : "Interact (E): nothing within 200cm");
    }

    private static Vec3 Rotate(Quat q, Vec3 v)
    {
        var tx = 2f * (q.Y * v.Z - q.Z * v.Y);
        var ty = 2f * (q.Z * v.X - q.X * v.Z);
        var tz = 2f * (q.X * v.Y - q.Y * v.X);
        return new Vec3(
            v.X + q.W * tx + (q.Y * tz - q.Z * ty),
            v.Y + q.W * ty + (q.Z * tx - q.X * tz),
            v.Z + q.W * tz + (q.X * ty - q.Y * tx));
    }

    private void ClearClickTokens()
    {
        foreach (var token in _clickTokens)
            _document.OffClick(token);
        _clickTokens.Clear();
    }
}
