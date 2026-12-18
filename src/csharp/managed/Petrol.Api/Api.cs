using System.Runtime.InteropServices;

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

public static class Mounts
{
    public static bool IsInstalled(string id) => Native.IsMountInstalled(id);
    public static bool IsMounted(string id) => Native.IsMountMounted(id);
    public static bool Enable(string id, int priority = 0) => Native.EnableMount(id, priority);
    public static bool Disable(string id) => Native.DisableMount(id);
    public static bool HasAsset(string mountId, string path, string ext) => Native.MountHasAsset(mountId, path, ext);
    public static byte[]? ReadBytes(string mountId, string path, string ext) => Native.MountReadBytes(mountId, path, ext);
    public static MountInfo[] List() => Native.ListMounts();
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

    public bool SetVisible(string elementId, bool visible) =>
        _handle != 0 && Native.SetUiVisible(_handle, elementId, visible);

    public void OnClick(string elementId, Action callback)
    {
        ArgumentNullException.ThrowIfNull(callback);
        if (_handle == 0)
            return;
        var token = Native.RegisterUiClick(_handle, elementId, callback);
        if (token != 0)
            _clickTokens.Add(token);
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
