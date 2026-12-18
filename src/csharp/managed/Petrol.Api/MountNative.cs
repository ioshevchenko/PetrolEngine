using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace Petrol;

// Mount plugins receive their own copy of Petrol.Api in a dedicated load context.
// These fields are bound there without touching the game-mode Native table.
#pragma warning disable CS0649
internal static unsafe class MountNative
{
    private static delegate* unmanaged[Cdecl]<uint, int> IsAppInstalledNative;
    private static delegate* unmanaged[Cdecl]<uint, byte*, int, int> GetAppDirectoryNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int> GetOverrideDirectoryNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, byte*, int, int> AddAssetNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int, int, int> RegisterLoaderNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int, int, int> RegisterBuiltLoaderNative;
    private static delegate* unmanaged[Cdecl]<byte*, int, int> ProvideLoaderBytesNative;
    private static delegate* unmanaged[Cdecl]<int, byte*, int, int> ProvideBuiltResourceNative;

    internal static bool IsBound =>
        IsAppInstalledNative != null && GetAppDirectoryNative != null &&
        GetOverrideDirectoryNative != null && AddAssetNative != null &&
        RegisterLoaderNative != null && RegisterBuiltLoaderNative != null &&
        ProvideLoaderBytesNative != null && ProvideBuiltResourceNative != null;

    internal static bool IsAppInstalled(uint appId) => IsAppInstalledNative(appId) != 0;

    internal static string? GetAppDirectory(uint appId)
    {
        var length = GetAppDirectoryNative(appId, null, 0);
        if (length < 0) return null;
        if (length == 0) return string.Empty;
        var bytes = new byte[length];
        fixed (byte* output = bytes)
        {
            if (GetAppDirectoryNative(appId, output, bytes.Length) < 0)
                return null;
        }
        return Encoding.UTF8.GetString(bytes);
    }

    internal static string? GetOverrideDirectory(string mountId)
    {
        var idUtf8 = Encoding.UTF8.GetBytes(mountId);
        fixed (byte* id = idUtf8)
        {
            var length = GetOverrideDirectoryNative(id, idUtf8.Length, null, 0);
            if (length < 0) return null;
            if (length == 0) return string.Empty;
            var bytes = new byte[length];
            fixed (byte* output = bytes)
            {
                if (GetOverrideDirectoryNative(id, idUtf8.Length, output, bytes.Length) < 0)
                    return null;
            }
            return Encoding.UTF8.GetString(bytes);
        }
    }

    internal static bool AddAsset(string path, string extension, byte[] bytes)
    {
        var pathUtf8 = Encoding.UTF8.GetBytes(path);
        var extensionUtf8 = Encoding.UTF8.GetBytes(extension);
        fixed (byte* pathBytes = pathUtf8, extensionBytes = extensionUtf8, data = bytes)
            return AddAssetNative(pathBytes, pathUtf8.Length, extensionBytes, extensionUtf8.Length,
                data, bytes.Length) != 0;
    }

    internal static bool RegisterLoader(string path, string extension, int resourceType, int loaderId)
    {
        var pathUtf8 = Encoding.UTF8.GetBytes(path);
        var extensionUtf8 = Encoding.UTF8.GetBytes(extension);
        fixed (byte* pathBytes = pathUtf8, extensionBytes = extensionUtf8)
            return RegisterLoaderNative(pathBytes, pathUtf8.Length, extensionBytes, extensionUtf8.Length,
                resourceType, loaderId) != 0;
    }

    internal static bool ProvideLoaderBytes(byte[] bytes)
    {
        fixed (byte* data = bytes)
            return ProvideLoaderBytesNative(data, bytes.Length) != 0;
    }

    internal static bool RegisterBuiltLoader(string path, string extension, int resourceType, int loaderId)
    {
        var pathUtf8 = Encoding.UTF8.GetBytes(path);
        var extensionUtf8 = Encoding.UTF8.GetBytes(extension);
        fixed (byte* pathBytes = pathUtf8, extensionBytes = extensionUtf8)
            return RegisterBuiltLoaderNative(pathBytes, pathUtf8.Length, extensionBytes, extensionUtf8.Length,
                resourceType, loaderId) != 0;
    }

    internal static bool ProvideBuiltResource(ResourceType type, byte[] payload)
    {
        fixed (byte* data = payload)
            return ProvideBuiltResourceNative((int)type, data, payload.Length) != 0;
    }
}
#pragma warning restore CS0649
