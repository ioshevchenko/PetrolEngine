using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Petrol;

// Coral registers these fields by name. UTF-8 bytes stay pinned only for the native call.
#pragma warning disable CS0649
internal static unsafe class Native
{
    private static delegate* unmanaged[Cdecl]<byte*, int, void> LogNative;
    private static delegate* unmanaged[Cdecl]<void> RequestReloadNative;
    private static delegate* unmanaged[Cdecl]<void> RequestQuitNative;
    private static delegate* unmanaged[Cdecl]<int, void> SetMouseCaptureNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, Vec3, ulong> SpawnNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> LoadSceneNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> IsAliveNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> DestroyNative;
    private static delegate* unmanaged[Cdecl]<ulong*, int, int> GetAllHandlesNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int> GetNameNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> GetRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> SetRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong, int> PlayStateHashNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int> PlayRedirectNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, float, int> SetVarNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong*, int, int> GetStatesNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, int> GetStateNameNative;
    private static delegate* unmanaged[Cdecl]<Vec3, Quat*, void> SetCameraTransformNative;
    private static delegate* unmanaged[Cdecl]<float, void> SetCameraFovNative;
    private static delegate* unmanaged[Cdecl]<Vec3> GetCameraPositionNative;
    private static delegate* unmanaged[Cdecl]<Vec3> GetMouseDeltaNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> GetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> SetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetMeshCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int, void> SetNodeVisibleNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int> PlayStateNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> IsKeyDownNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> IsKeyPressedNative;
    private static delegate* unmanaged[Cdecl]<int> GetMountCountNative;
    private static delegate* unmanaged[Cdecl]<int, NativeMountInfo*, byte*, byte*, int> GetMountInfoNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> IsMountInstalledNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> IsMountMountedNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int, int> EnableMountNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> DisableMountNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, byte*, int, int> MountHasAssetNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, byte*, int, byte*, int, int> MountReadBytesNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, ulong> LoadUiDocumentNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, ulong> LoadUiFromStringNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> CloseUiDocumentNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int> SetUiTextNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int, int> SetUiVisibleNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, ulong, delegate* unmanaged[Cdecl]<ulong, void>, ulong> OnUiClickNative;
    private static delegate* unmanaged[Cdecl]<int, void> SetUiInputModeNative;
    private static delegate* unmanaged[Cdecl]<int> GetUiInputModeNative;
    private static delegate* unmanaged[Cdecl]<int> GetProfileSectionCountNative;
    private static delegate* unmanaged[Cdecl]<int, NativeProfileSectionInfo*, byte*, int, byte*, int, int> GetProfileSectionNative;
    private static delegate* unmanaged[Cdecl]<double*, double*, double*, void> GetProfileFrameStatsNative;

    private static readonly Dictionary<ulong, Action> s_uiClicks = new();
    private static ulong s_nextUiToken;

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeMountInfo
    {
        internal int IdSize;
        internal int TitleSize;
        internal int Installed;
        internal int Mounted;
        internal int Required;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeProfileSectionInfo
    {
        internal int NameSize;
        internal int CategorySize;
        internal double LastMs;
        internal double AvgMs;
        internal double MaxMs;
        internal int Calls;
    }

    internal static bool IsBound => LogNative != null && RequestReloadNative != null &&
        RequestQuitNative != null && SetMouseCaptureNative != null &&
        IsAliveNative != null && DestroyNative != null && GetAllHandlesNative != null && GetNameNative != null &&
        GetRotationNative != null && SetRotationNative != null && PlayStateHashNative != null &&
        PlayRedirectNative != null && SetVarNative != null && GetStatesNative != null &&
        GetStateNameNative != null &&
        SetCameraTransformNative != null && SetCameraFovNative != null && GetCameraPositionNative != null &&
        GetMouseDeltaNative != null &&
        SpawnNative != null && LoadSceneNative != null &&
        GetPositionNative != null && SetPositionNative != null &&
        GetMeshCountNative != null && SetNodeVisibleNative != null && PlayStateNative != null &&
        IsKeyDownNative != null && IsKeyPressedNative != null &&
        GetMountCountNative != null && GetMountInfoNative != null &&
        IsMountInstalledNative != null && IsMountMountedNative != null &&
        EnableMountNative != null && DisableMountNative != null && MountHasAssetNative != null &&
        MountReadBytesNative != null && LoadUiDocumentNative != null && LoadUiFromStringNative != null &&
        CloseUiDocumentNative != null && SetUiTextNative != null && SetUiVisibleNative != null &&
        OnUiClickNative != null && SetUiInputModeNative != null && GetUiInputModeNative != null &&
        GetProfileSectionCountNative != null && GetProfileSectionNative != null &&
        GetProfileFrameStatsNative != null;

    internal static void Log(string message)
    {
        var utf8 = Encoding.UTF8.GetBytes(message);
        fixed (byte* bytes = utf8)
            LogNative(bytes, utf8.Length);
    }

    internal static void RequestReload() => RequestReloadNative();
    internal static void RequestQuit() => RequestQuitNative();
    internal static void SetMouseCapture(bool capture) => SetMouseCaptureNative(capture ? 1 : 0);

    internal static ulong Spawn(string path, Vec3 pos)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return SpawnNative(bytes, utf8.Length, pos);
    }

    internal static bool LoadScene(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return LoadSceneNative(bytes, utf8.Length) != 0;
    }

    internal static bool IsAlive(ulong handle) => IsAliveNative(handle) != 0;
    internal static void Destroy(ulong handle) => DestroyNative(handle);

    internal static ulong[] GetAllHandles()
    {
        var handles = new ulong[GetAllHandlesNative(null, 0)];
        fixed (ulong* output = handles)
            GetAllHandlesNative(output, handles.Length);
        return handles;
    }

    internal static string GetName(ulong handle)
    {
        var name = new byte[GetNameNative(handle, null, 0)];
        fixed (byte* output = name)
            GetNameNative(handle, output, name.Length);
        return Encoding.UTF8.GetString(name);
    }

    // Pass the 16-byte quaternion by address to use the same ABI on all hosts.
    internal static Quat GetRotation(ulong handle)
    {
        Quat rotation = Quat.Identity;
        GetRotationNative(handle, &rotation);
        return rotation;
    }

    internal static void SetRotation(ulong handle, Quat rotation) => SetRotationNative(handle, &rotation);

    internal static void SetCameraTransform(Vec3 position, Quat rotation) => SetCameraTransformNative(position, &rotation);
    internal static void SetCameraFov(float fov) => SetCameraFovNative(fov);
    internal static Vec3 GetCameraPosition() => GetCameraPositionNative();
    internal static Vec3 GetMouseDelta() => GetMouseDeltaNative();

    internal static Vec3 GetPosition(ulong handle) => GetPositionNative(handle);
    internal static void SetPosition(ulong handle, Vec3 pos) => SetPositionNative(handle, pos);
    internal static int GetMeshCount(ulong handle) => GetMeshCountNative(handle);

    internal static void SetNodeVisible(ulong handle, string nodeName, bool visible)
    {
        var utf8 = Encoding.UTF8.GetBytes(nodeName);
        fixed (byte* bytes = utf8)
            SetNodeVisibleNative(handle, bytes, utf8.Length, visible ? 1 : 0);
    }

    internal static bool PlayState(ulong handle, string state) => QueryObjectUtf8(handle, state, PlayStateNative);
    internal static bool PlayState(ulong handle, ulong state) => PlayStateHashNative(handle, state) != 0;
    internal static bool PlayRedirect(ulong handle, string redirect) => QueryObjectUtf8(handle, redirect, PlayRedirectNative);

    internal static bool SetVar(ulong handle, string name, float value)
    {
        var utf8 = Encoding.UTF8.GetBytes(name);
        fixed (byte* bytes = utf8)
            return SetVarNative(handle, bytes, utf8.Length, value) != 0;
    }

    internal static ulong[] GetStates(ulong handle)
    {
        var states = new ulong[GetStatesNative(handle, null, 0)];
        fixed (ulong* output = states)
            GetStatesNative(handle, output, states.Length);
        return states;
    }

    internal static string GetStateName(ulong handle, ulong state)
    {
        var name = new byte[GetStateNameNative(handle, state, null, 0)];
        if (name.Length == 0) return string.Empty;
        fixed (byte* output = name)
            GetStateNameNative(handle, state, output, name.Length);
        return Encoding.UTF8.GetString(name);
    }

    private static bool QueryObjectUtf8(ulong handle, string value,
        delegate* unmanaged[Cdecl]<ulong, byte*, int, int> query)
    {
        var utf8 = Encoding.UTF8.GetBytes(value);
        fixed (byte* bytes = utf8)
            return query(handle, bytes, utf8.Length) != 0;
    }

    private static bool QueryUtf8(string value, delegate* unmanaged[Cdecl]<byte*, int, int> query)
    {
        var utf8 = Encoding.UTF8.GetBytes(value);
        fixed (byte* bytes = utf8)
            return query(bytes, utf8.Length) != 0;
    }

    internal static bool IsKeyDown(string key) => QueryUtf8(key, IsKeyDownNative);
    internal static bool IsKeyPressed(string key) => QueryUtf8(key, IsKeyPressedNative);
    internal static bool IsMountInstalled(string id) => QueryUtf8(id, IsMountInstalledNative);
    internal static bool IsMountMounted(string id) => QueryUtf8(id, IsMountMountedNative);
    internal static bool DisableMount(string id) => QueryUtf8(id, DisableMountNative);

    internal static bool EnableMount(string id, int priority)
    {
        var utf8 = Encoding.UTF8.GetBytes(id);
        fixed (byte* bytes = utf8)
            return EnableMountNative(bytes, utf8.Length, priority) != 0;
    }

    internal static bool MountHasAsset(string mountId, string path, string ext)
    {
        var id = Encoding.UTF8.GetBytes(mountId);
        var assetPath = Encoding.UTF8.GetBytes(path);
        var extension = Encoding.UTF8.GetBytes(ext);
        fixed (byte* idBytes = id, pathBytes = assetPath, extBytes = extension)
            return MountHasAssetNative(idBytes, id.Length, pathBytes, assetPath.Length, extBytes, extension.Length) != 0;
    }

    internal static byte[]? MountReadBytes(string mountId, string path, string ext)
    {
        var id = Encoding.UTF8.GetBytes(mountId);
        var assetPath = Encoding.UTF8.GetBytes(path);
        var extension = Encoding.UTF8.GetBytes(ext);
        int size;
        fixed (byte* idBytes = id, pathBytes = assetPath, extBytes = extension)
            size = MountReadBytesNative(idBytes, id.Length, pathBytes, assetPath.Length, extBytes, extension.Length,
                null, 0);
        if (size < 0) return null;
        var bytes = new byte[size];
        if (bytes.Length == 0) return bytes;
        fixed (byte* idBytes = id, pathBytes = assetPath, extBytes = extension, output = bytes)
        {
            if (MountReadBytesNative(idBytes, id.Length, pathBytes, assetPath.Length, extBytes, extension.Length,
                    output, bytes.Length) < 0)
                return null;
        }
        return bytes;
    }

    internal static MountInfo[] ListMounts()
    {
        var mounts = new MountInfo[GetMountCountNative()];
        for (var index = 0; index < mounts.Length; ++index)
        {
            NativeMountInfo info = default;
            if (GetMountInfoNative(index, &info, null, null) == 0)
                throw new InvalidOperationException("The mount snapshot could not be read.");
            var id = new byte[info.IdSize];
            var title = new byte[info.TitleSize];
            fixed (byte* idBytes = id, titleBytes = title)
                GetMountInfoNative(index, &info, idBytes, titleBytes);
            mounts[index] = new MountInfo(Encoding.UTF8.GetString(id), Encoding.UTF8.GetString(title),
                info.Installed != 0, info.Mounted != 0, info.Required != 0);
        }
        return mounts;
    }

    internal static ulong LoadUiDocument(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return LoadUiDocumentNative(bytes, utf8.Length);
    }

    internal static ulong LoadUiFromString(string rml)
    {
        var utf8 = Encoding.UTF8.GetBytes(rml);
        fixed (byte* bytes = utf8)
            return LoadUiFromStringNative(bytes, utf8.Length);
    }

    internal static void CloseUiDocument(ulong handle) => CloseUiDocumentNative(handle);

    internal static bool SetUiText(ulong handle, string elementId, string text)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        var value = Encoding.UTF8.GetBytes(text);
        fixed (byte* idBytes = id, valueBytes = value)
            return SetUiTextNative(handle, idBytes, id.Length, valueBytes, value.Length) != 0;
    }

    internal static bool SetUiVisible(ulong handle, string elementId, bool visible)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        fixed (byte* idBytes = id)
            return SetUiVisibleNative(handle, idBytes, id.Length, visible ? 1 : 0) != 0;
    }

    internal static ulong RegisterUiClick(ulong handle, string elementId, Action callback)
    {
        var token = Interlocked.Increment(ref s_nextUiToken);
        s_uiClicks[token] = callback;
        var id = Encoding.UTF8.GetBytes(elementId);
        fixed (byte* idBytes = id)
        {
            delegate* unmanaged[Cdecl]<ulong, void> invoke = &InvokeUiClick;
            if (OnUiClickNative(handle, idBytes, id.Length, token, invoke) == 0)
            {
                s_uiClicks.Remove(token);
                return 0;
            }
        }
        return token;
    }

    internal static void UnregisterUiClicks(List<ulong> tokens)
    {
        foreach (var token in tokens)
            s_uiClicks.Remove(token);
    }

    internal static void ClearUiClicks() => s_uiClicks.Clear();

    internal static void SetUiInputMode(UiInputMode mode) => SetUiInputModeNative((int)mode);
    internal static UiInputMode GetUiInputMode() => (UiInputMode)GetUiInputModeNative();

    internal static ProfileFrameStats GetProfileFrameStats()
    {
        double last = 0, avg = 0, max = 0;
        GetProfileFrameStatsNative(&last, &avg, &max);
        return new ProfileFrameStats(last, avg, max);
    }

    internal static ProfileSection[] GetProfileSections()
    {
        var count = GetProfileSectionCountNative();
        if (count <= 0)
            return Array.Empty<ProfileSection>();
        var sections = new ProfileSection[count];
        for (var index = 0; index < count; ++index)
        {
            NativeProfileSectionInfo info = default;
            if (GetProfileSectionNative(index, &info, null, 0, null, 0) == 0)
                throw new InvalidOperationException("The profile snapshot could not be read.");
            var name = new byte[info.NameSize];
            var category = new byte[info.CategorySize];
            fixed (byte* nameBytes = name, categoryBytes = category)
            {
                if (GetProfileSectionNative(index, &info, nameBytes, name.Length,
                        categoryBytes, category.Length) == 0)
                    throw new InvalidOperationException("The profile snapshot could not be read.");
            }
            sections[index] = new ProfileSection(
                Encoding.UTF8.GetString(name),
                Encoding.UTF8.GetString(category),
                info.LastMs, info.AvgMs, info.MaxMs, info.Calls);
        }
        return sections;
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void InvokeUiClick(ulong token)
    {
        try
        {
            if (s_uiClicks.TryGetValue(token, out var callback))
                callback();
        }
        catch (Exception error)
        {
            try { Engine.Log(error.ToString()); }
            catch { }
        }
    }
}
#pragma warning restore CS0649
