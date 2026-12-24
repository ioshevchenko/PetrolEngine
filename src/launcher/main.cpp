// Thin PetrolEngine launcher. It depends only on platform system libraries,
// locates the runtime root from its own executable path, registers the native
// runtime directory (bin/<platform>/) for DLL/shared-library resolution and
// forwards execution to PetrolEngine.App's petrol_run_app().

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#include <climits>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace {
    using RunAppFn = int (*)(int, char**);

#ifdef _WIN32
    std::filesystem::path currentExecutablePath() {
        std::vector<wchar_t> buffer(MAX_PATH);
        for (;;) {
            const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                                    static_cast<DWORD>(buffer.size()));
            if (length == 0) return {};
            if (length < buffer.size() - 1) return std::filesystem::path(buffer.data());
            buffer.resize(buffer.size() * 2);
        }
    }

    std::string wideToUtf8(const wchar_t* text) {
        if (!text) return {};
        const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (size <= 1) return {};
        std::string result(static_cast<size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
        return result;
    }

    // Parse the wide command line into UTF-8 argv so non-ASCII paths survive on
    // Windows. CommandLineToArgvW is resolved dynamically so the launcher only
    // imports kernel32.
    std::vector<std::string> utf8ArgumentsFromCommandLine() {
        std::vector<std::string> args;
        const LPWSTR commandLine = GetCommandLineW();
        if (!commandLine) return args;
        using CommandLineToArgvWFn = LPWSTR* (WINAPI*)(LPCWSTR, int*);
        using LocalFreeFn = HLOCAL (WINAPI*)(HLOCAL);
        HMODULE shell32 = GetModuleHandleW(L"shell32.dll");
        if (!shell32) shell32 = LoadLibraryW(L"shell32.dll");
        if (!shell32) return args;
        const auto commandLineToArgvW =
                reinterpret_cast<CommandLineToArgvWFn>(
                        reinterpret_cast<void*>(GetProcAddress(shell32, "CommandLineToArgvW")));
        const auto localFree =
                reinterpret_cast<LocalFreeFn>(
                        reinterpret_cast<void*>(GetProcAddress(shell32, "LocalFree")));
        if (!commandLineToArgvW || !localFree) return args;
        int argc = 0;
        LPWSTR* argv = commandLineToArgvW(commandLine, &argc);
        if (!argv) return args;
        args.reserve(static_cast<size_t>(argc));
        for (int i = 0; i < argc; ++i) args.push_back(wideToUtf8(argv[i]));
        localFree(argv);
        return args;
    }

    int runApp(int fallbackArgc, char** fallbackArgv, const std::filesystem::path& root) {
        const auto appPath = root / "bin" / "win64" / "PetrolEngine.App.dll";
        std::filesystem::path candidate = appPath;
        std::error_code error;
        if (!std::filesystem::is_regular_file(candidate, error))
            candidate = root / "PetrolEngine.App.dll";

        HMODULE appModule = LoadLibraryW(candidate.wstring().c_str());
        if (!appModule) {
            std::fprintf(stderr,
                         "[launcher] Failed to load %s (error %lu)\n",
                         candidate.string().c_str(),
                         static_cast<unsigned long>(GetLastError()));
            return 1;
        }
        const auto runAppFn = reinterpret_cast<RunAppFn>(
                reinterpret_cast<void*>(GetProcAddress(appModule, "petrol_run_app")));
        if (!runAppFn) {
            std::fprintf(stderr, "[launcher] %s does not export petrol_run_app\n",
                         candidate.string().c_str());
            FreeLibrary(appModule);
            return 1;
        }

        std::vector<std::string> utf8Args = utf8ArgumentsFromCommandLine();
        std::vector<char*> argvStorage;
        if (!utf8Args.empty()) {
            argvStorage.reserve(utf8Args.size());
            for (auto& value : utf8Args) argvStorage.push_back(value.data());
            return runAppFn(static_cast<int>(argvStorage.size()), argvStorage.data());
        }
        return runAppFn(fallbackArgc, fallbackArgv);
    }
#else
    std::filesystem::path currentExecutablePath() {
#ifdef __APPLE__
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        std::vector<char> buffer(size + 1, '\0');
        if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
        std::error_code error;
        auto canonical = std::filesystem::weakly_canonical(buffer.data(), error);
        return error ? std::filesystem::path(buffer.data()) : canonical;
#else
        std::vector<char> buffer(PATH_MAX);
        const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
        if (length <= 0) return {};
        buffer[static_cast<size_t>(length)] = '\0';
        return std::filesystem::path(buffer.data());
#endif
    }

    int runApp(int argc, char** argv, const std::filesystem::path& root) {
#if defined(__APPLE__)
        const auto binDir = root / "bin" / "macos";
        const char* libraryName = "libPetrolEngine.App.so";
#else
        const auto binDir = root / "bin" / "linux64";
        const char* libraryName = "libPetrolEngine.App.so";
#endif
        std::filesystem::path libraryPath = binDir / libraryName;
        std::error_code error;
        if (!std::filesystem::is_regular_file(libraryPath, error)) {
#if defined(__APPLE__)
            const auto dylibPath = binDir / "libPetrolEngine.App.dylib";
            if (std::filesystem::is_regular_file(dylibPath, error)) libraryPath = dylibPath;
#endif
        }
        void* handle = ::dlopen(libraryPath.c_str(), RTLD_NOW | RTLD_GLOBAL);
        if (!handle) {
            const char* detail = ::dlerror();
            std::fprintf(stderr, "[launcher] Failed to load %s: %s\n",
                         libraryPath.c_str(), detail ? detail : "unknown error");
            return 1;
        }
        const auto runAppFn = reinterpret_cast<RunAppFn>(::dlsym(handle, "petrol_run_app"));
        if (!runAppFn) {
            std::fprintf(stderr, "[launcher] %s does not export petrol_run_app\n",
                         libraryPath.c_str());
            return 1;
        }
        return runAppFn(argc, argv);
    }
#endif
} // namespace

int main(int argc, char** argv) {
    const auto executablePath = currentExecutablePath();
    const auto root = executablePath.parent_path();
#ifdef _WIN32
    const auto nativeBinDir = root / "bin" / "win64";
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)) {
        SetDllDirectoryW(nativeBinDir.wstring().c_str());
    } else if (!AddDllDirectory(nativeBinDir.wstring().c_str())) {
        SetDllDirectoryW(nativeBinDir.wstring().c_str());
    }
#endif
    return runApp(argc, argv, root);
}
