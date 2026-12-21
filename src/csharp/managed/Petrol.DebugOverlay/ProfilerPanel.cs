using System.Globalization;
using System.Linq;
using System.Text;
using Petrol;

namespace Petrol.DebugOverlay;

internal sealed class ProfilerPanel
{
    private const float RefreshInterval = 0.25f;
    private const int MaxRows = 16;

    private readonly UiDocument _document;
    private float _elapsed = RefreshInterval;
    private string? _lastFrameText;
    private string? _lastListRml;
    private string? _lastMoreText;
    private bool? _lastMoreVisible;

    public ProfilerPanel(UiDocument document)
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

        var frame = Profiler.GetFrameStats();
        var frameText = string.Format(
            CultureInfo.InvariantCulture,
            "Frame {0:0.00} / {1:0.00} / {2:0.00} ms",
            frame.LastMs,
            frame.AvgMs,
            frame.MaxMs);
        if (!string.Equals(_lastFrameText, frameText, StringComparison.Ordinal))
        {
            _lastFrameText = frameText;
            _document.SetText("prof_frame", frameText);
        }

        var sections = Profiler.GetSections()
            .OrderByDescending(section => section.AvgMs)
            .ThenBy(section => section.Name, StringComparer.Ordinal)
            .ToArray();

        var visibleCount = Math.Min(MaxRows, sections.Length);
        var builder = new StringBuilder(visibleCount * 128);
        if (visibleCount == 0)
        {
            builder.Append("<div class=\"empty-note\">No profiler samples yet</div>");
        }
        else
        {
            for (var i = 0; i < visibleCount; ++i)
            {
                var section = sections[i];
                var label = string.IsNullOrEmpty(section.Category)
                    ? section.Name
                    : section.Category + ":" + section.Name;
                var escapedName = UI.EscapeRml(DebugOverlay.Truncate(label, 28));
                var values = string.Format(
                    CultureInfo.InvariantCulture,
                    "{0:0.00} / {1:0.00} / {2:0.00}  x{3}",
                    section.LastMs,
                    section.AvgMs,
                    section.MaxMs,
                    section.Calls);
                builder.Append("<div class=\"prof-row\"><span class=\"prof-col-name\">")
                    .Append(escapedName)
                    .Append("</span><span class=\"prof-col-vals\">")
                    .Append(values)
                    .Append("</span></div>");
            }
        }

        var listRml = builder.ToString();
        if (!string.Equals(_lastListRml, listRml, StringComparison.Ordinal))
        {
            _lastListRml = listRml;
            _document.SetInnerRml("prof_list", listRml);
        }

        var hiddenCount = sections.Length - visibleCount;
        var showMore = hiddenCount > 0;
        if (_lastMoreVisible != showMore)
        {
            _lastMoreVisible = showMore;
            _document.SetVisible("prof_more", showMore);
        }
        if (showMore)
        {
            var moreText = string.Format(CultureInfo.InvariantCulture, "... +{0} more", hiddenCount);
            if (!string.Equals(_lastMoreText, moreText, StringComparison.Ordinal))
            {
                _lastMoreText = moreText;
                _document.SetText("prof_more", moreText);
            }
        }
    }
}
