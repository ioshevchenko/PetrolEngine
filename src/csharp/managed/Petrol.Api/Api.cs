using System.Runtime.InteropServices;
using System.Text;

namespace Petrol;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct Vec3(float X, float Y, float Z);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct Quat(float X, float Y, float Z, float W)
{
    public static Quat Identity => new(0, 0, 0, 1);
}

public static class Engine
{
    public static void Log(string message) => Native.Log(message);

    // The host applies the request before the next frame, after this callback returns.
    public static void RequestReload() => Native.RequestReload();
    public static void RequestQuit() => Native.RequestQuit();
}

public static class Camera
{
    // Changes the first active scene camera. Field of view is in degrees.
    public static void SetTransform(Vec3 position, Quat rotation) => Native.SetCameraTransform(position, rotation);
    public static void SetFov(float fov) => Native.SetCameraFov(fov);
    public static Vec3 GetPosition() => Native.GetCameraPosition();
    public static Quat GetRotation() => Native.GetCameraRotation();
}

public static class Debug
{
    // The renderer currently has no world-space debug line pass.
    public static void DrawLine(Vec3 a, Vec3 b, Vec3 color) { }
}

public static class Input
{
    public static Vec3 GetMouseDelta() => Native.GetMouseDelta();
    public static bool IsKeyDown(string key) => Native.IsKeyDown(key);
    public static bool IsKeyPressed(string key) => Native.IsKeyPressed(key);
    // Locks the cursor to the window in SDL relative mode and reports relative mouse motion.
    public static void SetMouseCapture(bool capture) => Native.SetMouseCapture(capture);
}

public enum UiInputMode
{
    Passthrough = 0,
    Interactive = 1,
    Modal = 2,
}

public readonly record struct MountInfo(string Id, string Title, bool Installed, bool Mounted, bool Required = false);

public readonly record struct ResolvedResource(string MountId, string Path, string CanonicalUri);

public static class Mounts
{
    public static bool IsInstalled(string id) => Native.IsMountInstalled(id);
    public static bool IsMounted(string id) => Native.IsMountMounted(id);
    public static bool Enable(string id, int priority = 0) => Native.EnableMount(id, priority);
    public static bool Disable(string id) => Native.DisableMount(id);
    public static bool HasAsset(string mountId, string path, string ext) => Native.MountHasAsset(mountId, path, ext);
    public static byte[]? ReadBytes(string mountId, string path, string ext) => Native.MountReadBytes(mountId, path, ext);
    public static MountInfo[] List() => Native.ListMounts();

    // Resolves an explicit mount:// URI or an implicit resource path through the active
    // mount order and returns its actual source (mount id + normalized path + canonical URI).
    public static ResolvedResource? Resolve(string path, string extension = "resource")
    {
        var uri = Native.ResolveResource(path, extension);
        if (uri is null) return null;
        const string scheme = "mount://";
        if (!uri.StartsWith(scheme, StringComparison.Ordinal)) return null;
        var rest = uri[scheme.Length..];
        var slash = rest.IndexOf('/');
        if (slash <= 0) return null;
        return new ResolvedResource(rest[..slash], rest[(slash + 1)..], uri);
    }
}

/// <summary>
/// Isolated per-mode read/write file storage (analogous to s&amp;box FileSystem.Data).
/// All paths are relative, sandboxed to the mode's own data directory, and enforced by the native host.
/// </summary>
public static class Storage
{
    public static bool Exists(string path) => Native.StorageExists(path);
    public static byte[]? ReadBytes(string path) => Native.StorageReadBytes(path);
    public static bool WriteBytes(string path, ReadOnlySpan<byte> data) => Native.StorageWriteBytes(path, data);
    public static bool WriteBytes(string path, byte[] data) => Native.StorageWriteBytes(path, data);
    public static bool Delete(string path) => Native.StorageDelete(path);

    public static string? ReadText(string path)
    {
        var bytes = Native.StorageReadBytes(path);
        return bytes is null ? null : Encoding.UTF8.GetString(bytes);
    }

    public static bool WriteText(string path, string text) =>
        Native.StorageWriteBytes(path, Encoding.UTF8.GetBytes(text));
}

public static class UI
{
    public static void SetInputMode(UiInputMode mode) => Native.SetUiInputMode(mode);
    public static UiInputMode GetInputMode() => Native.GetUiInputMode();

    // Returns null when no RmlUi host is active or the document cannot be loaded.
    public static UiDocument? LoadDocument(string path)
    {
        var handle = Native.LoadUiDocument(path);
        return handle == 0 ? null : new UiDocument(handle);
    }

    public static UiDocument? LoadFromString(string rml)
    {
        var handle = Native.LoadUiFromString(rml);
        return handle == 0 ? null : new UiDocument(handle);
    }

    public static string EscapeRml(string text)
    {
        if (string.IsNullOrEmpty(text))
            return string.Empty;
        var builder = new System.Text.StringBuilder(text.Length);
        foreach (var ch in text)
        {
            switch (ch)
            {
                case '&': builder.Append("&amp;"); break;
                case '<': builder.Append("&lt;"); break;
                case '>': builder.Append("&gt;"); break;
                case '"': builder.Append("&quot;"); break;
                case '\'': builder.Append("&#39;"); break;
                default: builder.Append(ch); break;
            }
        }
        return builder.ToString();
    }

    internal static void Reset()
    {
        Native.ClearUiClicks();
    }
}

public sealed class UiDocument
{
    private readonly List<ulong> _clickTokens = new();
    private ulong _handle;

    internal UiDocument(ulong handle) => _handle = handle;

    public bool IsOpen => _handle != 0;

    public bool SetText(string elementId, string text) =>
        _handle != 0 && Native.SetUiText(_handle, elementId, text);

    public bool SetInnerRml(string elementId, string rml) =>
        _handle != 0 && Native.SetUiInnerRml(_handle, elementId, rml);

    public bool SetVisible(string elementId, bool visible) =>
        _handle != 0 && Native.SetUiVisible(_handle, elementId, visible);

    public bool SetClass(string elementId, string className, bool active) =>
        _handle != 0 && Native.SetUiClass(_handle, elementId, className, active);

    public string GetValue(string elementId) =>
        _handle == 0 ? string.Empty : Native.GetUiValue(_handle, elementId);

    public bool SetValue(string elementId, string value) =>
        _handle != 0 && Native.SetUiValue(_handle, elementId, value);

    public ulong OnClick(string elementId, Action callback)
    {
        ArgumentNullException.ThrowIfNull(callback);
        if (_handle == 0)
            return 0;
        var token = Native.RegisterUiClick(_handle, elementId, callback);
        if (token != 0)
            _clickTokens.Add(token);
        return token;
    }

    public void OffClick(ulong token)
    {
        if (token == 0)
            return;
        _clickTokens.Remove(token);
        Native.UnregisterUiClick(token);
    }

    public void Close()
    {
        if (_handle == 0)
            return;
        Native.CloseUiDocument(_handle);
        Native.UnregisterUiClicks(_clickTokens);
        _clickTokens.Clear();
        _handle = 0;
    }
}
