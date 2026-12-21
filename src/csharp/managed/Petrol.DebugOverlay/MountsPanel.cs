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

    public MountsPanel(UiDocument document)
    {
        _document = document;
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
    }

    private void ToggleMount(string mountId, bool currentlyMounted)
    {
        if (currentlyMounted)
            Mounts.Disable(mountId);
        else
            Mounts.Enable(mountId);
        Invalidate();
    }

    private void ClearClickTokens()
    {
        foreach (var token in _clickTokens)
            _document.OffClick(token);
        _clickTokens.Clear();
    }
}
