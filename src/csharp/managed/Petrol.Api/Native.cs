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
    private static delegate* unmanaged[Cdecl]<byte*, int, ulong> OpenSceneInstanceNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> ReleaseSceneInstanceNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetSceneInstanceObjectCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, ulong> GetSceneInstanceObjectHandleNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, uint> GetSceneInstanceObjectLocalIdNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, uint> GetSceneInstanceObjectParentLocalIdNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int> GetSceneInstanceObjectComponentCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, byte*, int, int> GetSceneInstanceComponentTypeNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int> GetSceneInstanceComponentPropertyCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, byte*, int, int> GetSceneInstancePropertyNameNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, int> GetSceneInstancePropertyKindNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, int> GetSceneInstancePropertyBoolNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, long> GetSceneInstancePropertyInt64Native;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, float> GetSceneInstancePropertyFloatNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, byte*, int, int> GetSceneInstancePropertyStringNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, Vec3> GetSceneInstancePropertyVec3Native;
    private static delegate* unmanaged[Cdecl]<ulong, int, int, int, uint> GetSceneInstancePropertyEntityNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> IsAliveNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> DestroyNative;
    private static delegate* unmanaged[Cdecl]<ulong*, int, int> GetAllHandlesNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int> GetNameNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> GetRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> SetRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> GetScaleNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> SetScaleNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong, int> PlayStateHashNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int> PlayRedirectNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> IsAnimatorEnabledNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, void> SetAnimatorEnabledNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> StopAnimatorNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetActiveSegmentCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, ulong*, float*, float*, int*, byte*, int, byte*, int, int*, int*, int> GetActiveSegmentInfoNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetAnimatorGlobalCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, float*, byte*, int, int> GetAnimatorGlobalInfoNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetAnimatorRedirectCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, byte*, int, int> GetAnimatorRedirectNameNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, float, int> SetVarNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong*, int, int> GetStatesNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int, int> GetStateNameNative;
    private static delegate* unmanaged[Cdecl]<Vec3, Quat*, void> SetCameraTransformNative;
    private static delegate* unmanaged[Cdecl]<float, void> SetCameraFovNative;
    private static delegate* unmanaged[Cdecl]<Vec3> GetCameraPositionNative;
    private static delegate* unmanaged[Cdecl]<Quat*, void> GetCameraRotationNative;
    private static delegate* unmanaged[Cdecl]<Vec3> GetMouseDeltaNative;
    private static delegate* unmanaged[Cdecl]<Vec3, Vec3, float, ulong*, Vec3*, Vec3*, float*, uint*, int> RaycastNative;
    private static delegate* unmanaged[Cdecl]<Vec3, Vec3, float, NativeRaycastHit*, int, int> RaycastAllNative;
    private static delegate* unmanaged[Cdecl]<Vec3, Vec3, Quat*, ulong*, int, int> OverlapBoxNative;
    private static delegate* unmanaged[Cdecl]<Vec3, float, float, ulong> CreateCharacterControllerNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> DestroyCharacterControllerNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> CharacterControllerSetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> CharacterControllerGetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> CharacterControllerSetVelocityNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> CharacterControllerGetVelocityNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> CharacterControllerIsOnGroundNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> CharacterControllerGetGroundNormalNative;
    private static delegate* unmanaged[Cdecl]<ulong, float, void> CharacterControllerMoveNative;
    private static delegate* unmanaged[Cdecl]<ulong, float, float, int> CharacterControllerSetSizeNative;
    private static delegate* unmanaged[Cdecl]<uint, ulong> ResolveBodyHandleNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, Quat*, float, void> MoveKinematicNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> GetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> SetPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong> GetParentNative;
    private static delegate* unmanaged[Cdecl]<ulong, ulong, int> SetParentNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetChildCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, ulong> GetChildHandleNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3> GetLocalPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Vec3, void> SetLocalPositionNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> GetLocalRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, Quat*, void> SetLocalRotationNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetMeshCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> IsVisibleNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, void> SetVisibleNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> GetNodeCountNative;
    private static delegate* unmanaged[Cdecl]<ulong, int, int*, int*, byte*, int, int> GetNodeInfoNative;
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
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, byte*, int, int> ResolveResourceNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, ulong> LoadUiDocumentNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, ulong> LoadUiFromStringNative;
    private static delegate* unmanaged[Cdecl]<ulong, void> CloseUiDocumentNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int> SetUiTextNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int> SetUiInnerRmlNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, int, int> SetUiVisibleNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int, int> SetUiClassNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int> GetUiValueNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, byte*, int, int> SetUiValueNative;
    private static delegate* unmanaged[Cdecl]<ulong, byte*, int, ulong, delegate* unmanaged[Cdecl]<ulong, void>, ulong> OnUiClickNative;
    private static delegate* unmanaged[Cdecl]<ulong, int> OffUiClickNative;
    private static delegate* unmanaged[Cdecl]<int, void> SetUiInputModeNative;
    private static delegate* unmanaged[Cdecl]<int> GetUiInputModeNative;
    private static delegate* unmanaged[Cdecl]<int> GetProfileSectionCountNative;
    private static delegate* unmanaged[Cdecl]<int, NativeProfileSectionInfo*, byte*, int, byte*, int, int> GetProfileSectionNative;
    private static delegate* unmanaged[Cdecl]<double*, double*, double*, void> GetProfileFrameStatsNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> StorageExistsNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int> StorageReadBytesNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int> StorageWriteBytesNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> StorageDeleteNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> GetLastSceneInstanceErrorNative;

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeRaycastHit
    {
        internal ulong Handle;
        internal Vec3 Point;
        internal Vec3 Normal;
        internal float Distance;
        internal uint BodyId;
    }

    private readonly struct UiClickEntry(ulong nativeId, Action callback)
    {
        internal readonly ulong NativeId = nativeId;
        internal readonly Action Callback = callback;
    }

    private static readonly Dictionary<ulong, UiClickEntry> s_uiClicks = new();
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
        PlayRedirectNative != null && IsAnimatorEnabledNative != null &&
        SetAnimatorEnabledNative != null && StopAnimatorNative != null &&
        GetActiveSegmentCountNative != null && GetActiveSegmentInfoNative != null &&
        GetAnimatorGlobalCountNative != null && GetAnimatorGlobalInfoNative != null &&
        GetAnimatorRedirectCountNative != null && GetAnimatorRedirectNameNative != null &&
        SetVarNative != null && GetStatesNative != null &&
        GetStateNameNative != null &&
        SetCameraTransformNative != null && SetCameraFovNative != null && GetCameraPositionNative != null &&
        GetCameraRotationNative != null &&
        GetMouseDeltaNative != null &&
        SpawnNative != null && LoadSceneNative != null &&
        OpenSceneInstanceNative != null && ReleaseSceneInstanceNative != null &&
        GetSceneInstanceObjectCountNative != null &&
        GetSceneInstanceObjectHandleNative != null &&
        GetSceneInstanceObjectLocalIdNative != null &&
        GetSceneInstanceObjectParentLocalIdNative != null &&
        GetLastSceneInstanceErrorNative != null &&
        GetSceneInstanceObjectComponentCountNative != null &&
        GetSceneInstanceComponentTypeNative != null &&
        GetSceneInstanceComponentPropertyCountNative != null &&
        GetSceneInstancePropertyNameNative != null && GetSceneInstancePropertyKindNative != null &&
        GetSceneInstancePropertyBoolNative != null && GetSceneInstancePropertyInt64Native != null &&
        GetSceneInstancePropertyFloatNative != null && GetSceneInstancePropertyStringNative != null &&
        GetSceneInstancePropertyVec3Native != null && GetSceneInstancePropertyEntityNative != null &&
        RaycastNative != null && RaycastAllNative != null && OverlapBoxNative != null &&
        CreateCharacterControllerNative != null && DestroyCharacterControllerNative != null &&
        CharacterControllerSetPositionNative != null && CharacterControllerGetPositionNative != null &&
        CharacterControllerSetVelocityNative != null && CharacterControllerGetVelocityNative != null &&
        CharacterControllerIsOnGroundNative != null && CharacterControllerGetGroundNormalNative != null &&
        CharacterControllerMoveNative != null && CharacterControllerSetSizeNative != null &&
        ResolveBodyHandleNative != null && MoveKinematicNative != null &&
        GetPositionNative != null && SetPositionNative != null &&
        GetParentNative != null && SetParentNative != null &&
        GetChildCountNative != null && GetChildHandleNative != null &&
        GetLocalPositionNative != null && SetLocalPositionNative != null &&
        GetLocalRotationNative != null && SetLocalRotationNative != null &&
        GetScaleNative != null && SetScaleNative != null &&
        GetMeshCountNative != null && IsVisibleNative != null && SetVisibleNative != null &&
        GetNodeCountNative != null && GetNodeInfoNative != null &&
        SetNodeVisibleNative != null && PlayStateNative != null &&
        IsKeyDownNative != null && IsKeyPressedNative != null &&
        GetMountCountNative != null && GetMountInfoNative != null &&
        IsMountInstalledNative != null && IsMountMountedNative != null &&
        EnableMountNative != null && DisableMountNative != null && MountHasAssetNative != null &&
        MountReadBytesNative != null && ResolveResourceNative != null &&
        LoadUiDocumentNative != null && LoadUiFromStringNative != null &&
        CloseUiDocumentNative != null && SetUiTextNative != null &&
        SetUiInnerRmlNative != null && SetUiVisibleNative != null && SetUiClassNative != null &&
        GetUiValueNative != null && SetUiValueNative != null &&
        OnUiClickNative != null && OffUiClickNative != null &&
        SetUiInputModeNative != null && GetUiInputModeNative != null &&
        GetProfileSectionCountNative != null && GetProfileSectionNative != null &&
        GetProfileFrameStatsNative != null &&
        StorageExistsNative != null && StorageReadBytesNative != null &&
        StorageWriteBytesNative != null && StorageDeleteNative != null;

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

    internal static ulong OpenSceneInstance(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return OpenSceneInstanceNative(bytes, utf8.Length);
    }

    internal static string? TakeLastSceneInstanceError()
    {
        var error = GetLastSceneInstanceError();
        return string.IsNullOrEmpty(error) ? null : error;
    }

    internal static void ReleaseSceneInstance(ulong token) => ReleaseSceneInstanceNative(token);
    internal static int GetSceneInstanceObjectCount(ulong token) =>
        GetSceneInstanceObjectCountNative(token);
    internal static ulong GetSceneInstanceObjectHandle(ulong token, int index) =>
        GetSceneInstanceObjectHandleNative(token, index);
    internal static uint GetSceneInstanceObjectLocalId(ulong token, int index) =>
        GetSceneInstanceObjectLocalIdNative(token, index);
    internal static uint GetSceneInstanceObjectParentLocalId(ulong token, int index) =>
        GetSceneInstanceObjectParentLocalIdNative(token, index);

    internal static string GetLastSceneInstanceError() =>
        ReadBuffer((outBytes, cap) => GetLastSceneInstanceErrorNative(outBytes, cap));
    internal static int GetSceneInstanceObjectComponentCount(ulong token, int index) =>
        GetSceneInstanceObjectComponentCountNative(token, index);
    internal static string GetSceneInstanceComponentType(ulong token, int objectIndex, int componentIndex) =>
        ReadBuffer((outBytes, cap) => GetSceneInstanceComponentTypeNative(
            token, objectIndex, componentIndex, outBytes, cap));
    internal static int GetSceneInstanceComponentPropertyCount(ulong token, int objectIndex, int componentIndex) =>
        GetSceneInstanceComponentPropertyCountNative(token, objectIndex, componentIndex);
    internal static string GetSceneInstancePropertyName(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        ReadBuffer((outBytes, cap) => GetSceneInstancePropertyNameNative(
            token, objectIndex, componentIndex, propertyIndex, outBytes, cap));
    internal static int GetSceneInstancePropertyKind(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyKindNative(token, objectIndex, componentIndex, propertyIndex);
    internal static bool GetSceneInstancePropertyBool(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyBoolNative(token, objectIndex, componentIndex, propertyIndex) != 0;
    internal static long GetSceneInstancePropertyInt64(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyInt64Native(token, objectIndex, componentIndex, propertyIndex);
    internal static float GetSceneInstancePropertyFloat(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyFloatNative(token, objectIndex, componentIndex, propertyIndex);
    internal static string GetSceneInstancePropertyString(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        ReadBuffer((outBytes, cap) => GetSceneInstancePropertyStringNative(
            token, objectIndex, componentIndex, propertyIndex, outBytes, cap));
    internal static Vec3 GetSceneInstancePropertyVec3(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyVec3Native(token, objectIndex, componentIndex, propertyIndex);
    internal static uint GetSceneInstancePropertyEntity(ulong token, int objectIndex, int componentIndex,
        int propertyIndex) =>
        GetSceneInstancePropertyEntityNative(token, objectIndex, componentIndex, propertyIndex);

    private unsafe delegate int BufferReader(byte* output, int capacity);

    private static string ReadBuffer(BufferReader reader)
    {
        var size = reader(null, 0);
        if (size <= 0) return string.Empty;
        var buffer = new byte[size];
        fixed (byte* output = buffer)
        {
            if (reader(output, buffer.Length) < 0)
                return string.Empty;
        }
        return Encoding.UTF8.GetString(buffer);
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

    internal static Vec3 GetScale(ulong handle) => GetScaleNative(handle);
    internal static void SetScale(ulong handle, Vec3 scale) => SetScaleNative(handle, scale);

    internal static void SetCameraTransform(Vec3 position, Quat rotation) => SetCameraTransformNative(position, &rotation);
    internal static void SetCameraFov(float fov) => SetCameraFovNative(fov);
    internal static Vec3 GetCameraPosition() => GetCameraPositionNative();
    internal static unsafe Quat GetCameraRotation()
    {
        Quat rotation = Quat.Identity;
        GetCameraRotationNative(&rotation);
        return rotation;
    }
    internal static Vec3 GetMouseDelta() => GetMouseDeltaNative();

    internal static unsafe bool Raycast(Vec3 origin, Vec3 direction, float maxDistance,
        out ulong handle, out Vec3 point, out Vec3 normal, out float distance, out uint bodyId)
    {
        ulong handleValue = 0;
        Vec3 pointValue = default;
        Vec3 normalValue = default;
        float distanceValue = 0f;
        uint bodyIdValue = 0;
        var hit = RaycastNative(origin, direction, maxDistance,
            &handleValue, &pointValue, &normalValue, &distanceValue, &bodyIdValue) != 0;
        handle = handleValue;
        point = pointValue;
        normal = normalValue;
        distance = distanceValue;
        bodyId = bodyIdValue;
        return hit;
    }

    internal static unsafe NativeRaycastHit[] RaycastAll(Vec3 origin, Vec3 direction, float maxDistance)
    {
        var count = RaycastAllNative(origin, direction, maxDistance, null, 0);
        if (count <= 0)
            return Array.Empty<NativeRaycastHit>();
        var hits = new NativeRaycastHit[count];
        fixed (NativeRaycastHit* output = hits)
        {
            var written = RaycastAllNative(origin, direction, maxDistance, output, hits.Length);
            if (written < 0) return Array.Empty<NativeRaycastHit>();
            if (written < hits.Length)
                Array.Resize(ref hits, written);
        }
        return hits;
    }

    internal static unsafe ulong[] OverlapBox(Vec3 center, Vec3 halfExtents, Quat rotation)
    {
        var rotationValue = rotation;
        var count = OverlapBoxNative(center, halfExtents, &rotationValue, null, 0);
        if (count <= 0)
            return Array.Empty<ulong>();
        var handles = new ulong[count];
        fixed (ulong* output = handles)
            OverlapBoxNative(center, halfExtents, &rotationValue, output, handles.Length);
        return handles;
    }

    internal static ulong ResolveBodyHandle(uint bodyId) => ResolveBodyHandleNative(bodyId);

    internal static ulong CreateCharacterController(Vec3 position, float radius, float height) =>
        CreateCharacterControllerNative(position, radius, height);
    internal static void DestroyCharacterController(ulong handle)
    {
        if (handle != 0) DestroyCharacterControllerNative(handle);
    }
    internal static void CharacterControllerSetPosition(ulong handle, Vec3 position) =>
        CharacterControllerSetPositionNative(handle, position);
    internal static Vec3 CharacterControllerGetPosition(ulong handle) =>
        CharacterControllerGetPositionNative(handle);
    internal static void CharacterControllerSetVelocity(ulong handle, Vec3 velocity) =>
        CharacterControllerSetVelocityNative(handle, velocity);
    internal static Vec3 CharacterControllerGetVelocity(ulong handle) =>
        CharacterControllerGetVelocityNative(handle);
    internal static bool CharacterControllerIsOnGround(ulong handle) =>
        CharacterControllerIsOnGroundNative(handle) != 0;
    internal static Vec3 CharacterControllerGetGroundNormal(ulong handle) =>
        CharacterControllerGetGroundNormalNative(handle);
    internal static void CharacterControllerMove(ulong handle, float dt) =>
        CharacterControllerMoveNative(handle, dt);
    internal static bool CharacterControllerSetSize(ulong handle, float radius, float height) =>
        CharacterControllerSetSizeNative(handle, radius, height) != 0;

    internal static unsafe void MoveKinematic(ulong handle, Vec3 targetPosition, Quat targetRotation, float dt)
    {
        var rotation = targetRotation;
        MoveKinematicNative(handle, targetPosition, &rotation, dt);
    }

    internal static Vec3 GetPosition(ulong handle) => GetPositionNative(handle);
    internal static void SetPosition(ulong handle, Vec3 pos) => SetPositionNative(handle, pos);
    internal static ulong GetParent(ulong handle) => GetParentNative(handle);
    internal static bool SetParent(ulong handle, ulong parentHandle) =>
        SetParentNative(handle, parentHandle) != 0;
    internal static int GetChildCount(ulong handle) => GetChildCountNative(handle);
    internal static ulong GetChildHandle(ulong handle, int index) =>
        GetChildHandleNative(handle, index);
    internal static Vec3 GetLocalPosition(ulong handle) => GetLocalPositionNative(handle);
    internal static void SetLocalPosition(ulong handle, Vec3 pos) => SetLocalPositionNative(handle, pos);
    internal static unsafe Quat GetLocalRotation(ulong handle)
    {
        Quat rotation = Quat.Identity;
        GetLocalRotationNative(handle, &rotation);
        return rotation;
    }
    internal static unsafe void SetLocalRotation(ulong handle, Quat rotation) =>
        SetLocalRotationNative(handle, &rotation);
    internal static int GetMeshCount(ulong handle) => GetMeshCountNative(handle);
    internal static bool IsVisible(ulong handle) => IsVisibleNative(handle) != 0;
    internal static void SetVisible(ulong handle, bool visible) => SetVisibleNative(handle, visible ? 1 : 0);

    internal static SceneNodeInfo[] GetNodes(ulong handle)
    {
        var count = GetNodeCountNative(handle);
        if (count <= 0)
            return Array.Empty<SceneNodeInfo>();
        var nodes = new SceneNodeInfo[count];
        for (var i = 0; i < count; ++i)
        {
            int depth = 0, visible = 0;
            var size = GetNodeInfoNative(handle, i, &depth, &visible, null, 0);
            if (size < 0)
            {
                nodes[i] = new SceneNodeInfo(string.Empty, 0, false);
                continue;
            }
            string name;
            if (size == 0)
            {
                name = string.Empty;
            }
            else
            {
                var buffer = new byte[size];
                fixed (byte* output = buffer)
                    GetNodeInfoNative(handle, i, &depth, &visible, output, buffer.Length);
                name = Encoding.UTF8.GetString(buffer);
            }
            nodes[i] = new SceneNodeInfo(name, depth, visible != 0);
        }
        return nodes;
    }

    internal static void SetNodeVisible(ulong handle, string nodeName, bool visible)
    {
        var utf8 = Encoding.UTF8.GetBytes(nodeName);
        fixed (byte* bytes = utf8)
            SetNodeVisibleNative(handle, bytes, utf8.Length, visible ? 1 : 0);
    }

    internal static bool PlayState(ulong handle, string state) => QueryObjectUtf8(handle, state, PlayStateNative);
    internal static bool PlayState(ulong handle, ulong state) => PlayStateHashNative(handle, state) != 0;

    internal static bool IsAnimatorEnabled(ulong handle) => IsAnimatorEnabledNative(handle) != 0;
    internal static void SetAnimatorEnabled(ulong handle, bool enabled) => SetAnimatorEnabledNative(handle, enabled ? 1 : 0);
    internal static void StopAnimator(ulong handle) => StopAnimatorNative(handle);

    internal static AnimatorSegmentInfo[] GetActiveSegments(ulong handle)
    {
        var count = GetActiveSegmentCountNative(handle);
        if (count <= 0)
            return Array.Empty<AnimatorSegmentInfo>();
        var list = new List<AnimatorSegmentInfo>(count);
        for (var i = 0; i < count; ++i)
        {
            ulong stateHash = 0;
            float elapsed = 0f, speed = 1f;
            int looping = 0, segSize = 0, stateSize = 0;
            if (GetActiveSegmentInfoNative(handle, i, &stateHash, &elapsed, &speed, &looping,
                    null, 0, null, 0, &segSize, &stateSize) == 0)
                continue;
            var segBuf = segSize > 0 ? new byte[segSize] : Array.Empty<byte>();
            var stBuf = stateSize > 0 ? new byte[stateSize] : Array.Empty<byte>();
            fixed (byte* segPtr = segBuf, stPtr = stBuf)
            {
                GetActiveSegmentInfoNative(handle, i, &stateHash, &elapsed, &speed, &looping,
                    segPtr, segBuf.Length, stPtr, stBuf.Length, &segSize, &stateSize);
            }
            list.Add(new AnimatorSegmentInfo(
                Encoding.UTF8.GetString(segBuf),
                Encoding.UTF8.GetString(stBuf),
                stateHash, elapsed, speed, looping != 0));
        }
        return list.ToArray();
    }

    internal static AnimatorVarInfo[] GetAnimatorGlobals(ulong handle)
    {
        var count = GetAnimatorGlobalCountNative(handle);
        if (count <= 0)
            return Array.Empty<AnimatorVarInfo>();
        var list = new List<AnimatorVarInfo>(count);
        for (var i = 0; i < count; ++i)
        {
            float value = 0f;
            var size = GetAnimatorGlobalInfoNative(handle, i, &value, null, 0);
            if (size < 0) continue;
            var buf = size > 0 ? new byte[size] : Array.Empty<byte>();
            fixed (byte* ptr = buf)
                GetAnimatorGlobalInfoNative(handle, i, &value, ptr, buf.Length);
            list.Add(new AnimatorVarInfo(Encoding.UTF8.GetString(buf), value));
        }
        return list.ToArray();
    }

    internal static string[] GetAnimatorRedirects(ulong handle)
    {
        var count = GetAnimatorRedirectCountNative(handle);
        if (count <= 0)
            return Array.Empty<string>();
        var list = new List<string>(count);
        for (var i = 0; i < count; ++i)
        {
            var size = GetAnimatorRedirectNameNative(handle, i, null, 0);
            if (size < 0) continue;
            var buf = size > 0 ? new byte[size] : Array.Empty<byte>();
            fixed (byte* ptr = buf)
                GetAnimatorRedirectNameNative(handle, i, ptr, buf.Length);
            list.Add(Encoding.UTF8.GetString(buf));
        }
        return list.ToArray();
    }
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

    internal static string? ResolveResource(string path, string extension)
    {
        var pathUtf8 = Encoding.UTF8.GetBytes(path);
        var extensionUtf8 = Encoding.UTF8.GetBytes(extension);
        int size;
        fixed (byte* pathBytes = pathUtf8, extensionBytes = extensionUtf8)
            size = ResolveResourceNative(pathBytes, pathUtf8.Length, extensionBytes, extensionUtf8.Length,
                null, 0);
        if (size <= 0) return null;
        var bytes = new byte[size];
        fixed (byte* pathBytes = pathUtf8, extensionBytes = extensionUtf8, output = bytes)
        {
            if (ResolveResourceNative(pathBytes, pathUtf8.Length, extensionBytes, extensionUtf8.Length,
                    output, bytes.Length) < 0)
                return null;
        }
        return Encoding.UTF8.GetString(bytes);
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

    internal static bool SetUiInnerRml(ulong handle, string elementId, string rml)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        var value = Encoding.UTF8.GetBytes(rml);
        fixed (byte* idBytes = id, valueBytes = value)
            return SetUiInnerRmlNative(handle, idBytes, id.Length, valueBytes, value.Length) != 0;
    }

    internal static bool SetUiVisible(ulong handle, string elementId, bool visible)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        fixed (byte* idBytes = id)
            return SetUiVisibleNative(handle, idBytes, id.Length, visible ? 1 : 0) != 0;
    }

    internal static bool SetUiClass(ulong handle, string elementId, string className, bool active)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        var cls = Encoding.UTF8.GetBytes(className);
        fixed (byte* idBytes = id, clsBytes = cls)
            return SetUiClassNative(handle, idBytes, id.Length, clsBytes, cls.Length, active ? 1 : 0) != 0;
    }

    internal static string GetUiValue(ulong handle, string elementId)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        fixed (byte* idBytes = id)
        {
            var size = GetUiValueNative(handle, idBytes, id.Length, null, 0);
            if (size <= 0)
                return string.Empty;
            var buffer = new byte[size];
            fixed (byte* output = buffer)
                GetUiValueNative(handle, idBytes, id.Length, output, buffer.Length);
            return Encoding.UTF8.GetString(buffer);
        }
    }

    internal static bool SetUiValue(ulong handle, string elementId, string value)
    {
        var id = Encoding.UTF8.GetBytes(elementId);
        var val = Encoding.UTF8.GetBytes(value);
        fixed (byte* idBytes = id, valBytes = val)
            return SetUiValueNative(handle, idBytes, id.Length, valBytes, val.Length) != 0;
    }

    internal static ulong RegisterUiClick(ulong handle, string elementId, Action callback)
    {
        var token = Interlocked.Increment(ref s_nextUiToken);
        var id = Encoding.UTF8.GetBytes(elementId);
        ulong nativeId;
        fixed (byte* idBytes = id)
        {
            delegate* unmanaged[Cdecl]<ulong, void> invoke = &InvokeUiClick;
            nativeId = OnUiClickNative(handle, idBytes, id.Length, token, invoke);
        }
        if (nativeId == 0)
            return 0;
        s_uiClicks[token] = new UiClickEntry(nativeId, callback);
        return token;
    }

    internal static void UnregisterUiClick(ulong token)
    {
        if (token == 0 || !s_uiClicks.Remove(token, out var entry))
            return;
        if (OffUiClickNative != null && entry.NativeId != 0)
            OffUiClickNative(entry.NativeId);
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

    internal static bool StorageExists(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return StorageExistsNative(bytes, utf8.Length) != 0;
    }

    internal static byte[]? StorageReadBytes(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* pathBytes = utf8)
        {
            var size = StorageReadBytesNative(pathBytes, utf8.Length, null, 0);
            if (size < 0) return null;
            if (size == 0) return Array.Empty<byte>();
            var buffer = new byte[size];
            fixed (byte* output = buffer)
            {
                var read = StorageReadBytesNative(pathBytes, utf8.Length, output, buffer.Length);
                return read < 0 ? null : buffer;
            }
        }
    }

    internal static bool StorageWriteBytes(string path, ReadOnlySpan<byte> data)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* pathBytes = utf8)
        fixed (byte* dataBytes = data)
            return StorageWriteBytesNative(pathBytes, utf8.Length, dataBytes, data.Length) != 0;
    }

    internal static bool StorageDelete(string path)
    {
        var utf8 = Encoding.UTF8.GetBytes(path);
        fixed (byte* bytes = utf8)
            return StorageDeleteNative(bytes, utf8.Length) != 0;
    }

    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void InvokeUiClick(ulong token)
    {
        try
        {
            if (s_uiClicks.TryGetValue(token, out var entry))
                entry.Callback();
        }
        catch (Exception error)
        {
            try { Engine.Log(error.ToString()); }
            catch { }
        }
    }
}
#pragma warning restore CS0649
