namespace Petrol;

// Marks a component property for automatic population from SceneAssetEntity component
// descriptors (and for display in the debug overlay). Lives exclusively in Petrol.Api;
// the engine core has no reflection/Property concept.
[AttributeUsage(AttributeTargets.Property)]
public sealed class PropertyAttribute : Attribute
{
    public PropertyAttribute() { }

    public PropertyAttribute(string name)
    {
        Name = name;
    }

    // Optional descriptor name override. When null/empty the CLR property name is used.
    public string? Name { get; set; }
}

public enum ComponentPropertyKind : byte
{
    Bool = 0,
    Int = 1,
    Long = 2,
    Float = 3,
    String = 4,
    Vec3 = 5,
    Entity = 6,
}

// Read/write view of one [Property] member of a live component instance. Exposed so
// sandboxed modes (Petrol.DebugOverlay) can inspect/edit component properties without
// being granted reflection APIs.
public sealed class ComponentPropertyInfo
{
    private readonly Component _component;
    private readonly ComponentRegistry.PropertyAccessor _accessor;

    internal ComponentPropertyInfo(Component component, ComponentRegistry.PropertyAccessor accessor)
    {
        _component = component;
        _accessor = accessor;
    }

    public string Name => _accessor.Name;
    public string PropertyName => _accessor.PropertyName;
    public ComponentPropertyKind Kind => _accessor.Kind;
    public bool CanWrite => _accessor.CanWrite;

    public object? Value
    {
        get
        {
            try { return _accessor.Get(_component); }
            catch (Exception error)
            {
                Engine.Log(error.ToString());
                return null;
            }
        }
        set
        {
            if (!_accessor.CanWrite) return;
            try
            {
                if (_accessor.TryConvert(value, out var converted))
                    _accessor.Set(_component, converted);
            }
            catch (Exception error)
            {
                Engine.Log(error.ToString());
            }
        }
    }

    public string FormatValue()
    {
        var value = Value;
        return value switch
        {
            null => "null",
            bool b => b ? "true" : "false",
            int i => i.ToString(System.Globalization.CultureInfo.InvariantCulture),
            long l => l.ToString(System.Globalization.CultureInfo.InvariantCulture),
            float f => f.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture),
            string s => s,
            Vec3 v => string.Format(System.Globalization.CultureInfo.InvariantCulture,
                "{0:0.##}, {1:0.##}, {2:0.##}", v.X, v.Y, v.Z),
            GameObject go => go.Name,
            _ => value.ToString() ?? string.Empty,
        };
    }

    public bool TrySetFromString(string? text)
    {
        if (!_accessor.CanWrite) return false;
        text ??= string.Empty;
        try
        {
            object? value;
            var trimmed = text.Trim();
            switch (_accessor.Kind)
            {
            case ComponentPropertyKind.Bool:
                if (trimmed.Equals("true", StringComparison.OrdinalIgnoreCase) ||
                    trimmed.Equals("1", StringComparison.Ordinal) ||
                    trimmed.Equals("yes", StringComparison.OrdinalIgnoreCase))
                    value = true;
                else if (trimmed.Equals("false", StringComparison.OrdinalIgnoreCase) ||
                         trimmed.Equals("0", StringComparison.Ordinal) ||
                         trimmed.Equals("no", StringComparison.OrdinalIgnoreCase))
                    value = false;
                else
                    return false;
                break;
            case ComponentPropertyKind.Int:
                if (!int.TryParse(trimmed, System.Globalization.NumberStyles.Integer,
                        System.Globalization.CultureInfo.InvariantCulture, out var intValue))
                    return false;
                value = intValue;
                break;
            case ComponentPropertyKind.Long:
                if (!long.TryParse(trimmed, System.Globalization.NumberStyles.Integer,
                        System.Globalization.CultureInfo.InvariantCulture, out var longValue))
                    return false;
                value = longValue;
                break;
            case ComponentPropertyKind.Float:
                if (!float.TryParse(trimmed, System.Globalization.NumberStyles.Float,
                        System.Globalization.CultureInfo.InvariantCulture, out var floatValue) ||
                    !float.IsFinite(floatValue))
                    return false;
                value = floatValue;
                break;
            case ComponentPropertyKind.String:
                value = text;
                break;
            default:
                return false;
            }
            _accessor.Set(_component, value);
            return true;
        }
        catch (Exception error)
        {
            Engine.Log(error.ToString());
            return false;
        }
    }

    public bool TryToggleBool()
    {
        if (_accessor.Kind != ComponentPropertyKind.Bool || !_accessor.CanWrite)
            return false;
        try
        {
            var current = _accessor.Get(_component) is bool b && b;
            _accessor.Set(_component, !current);
            return true;
        }
        catch (Exception error)
        {
            Engine.Log(error.ToString());
            return false;
        }
    }
}
