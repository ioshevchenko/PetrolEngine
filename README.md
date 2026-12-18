# PetrolEngine

PetrolEngine is a C++20 game engine built around Diligent Engine (rendering), Jolt Physics
(physics), SDL3 (platform/windowing), RmlUi (HTML/CSS UI), Coral (C# runtime) and a dynamic
C++ module system. It provides neutral core subsystems for rendering, world/scene management,
animation, audio, input, networking, scripting callbacks, Game Mounts (virtual file/package
mounts) and a CMake SDK for building external modules.

## Dependencies

### Git submodules (`third_party/`)

The engine dependencies are tracked as submodules:

- `third_party/SDL3`
- `third_party/Jolt`
- `third_party/pugixml`
- `third_party/curl`
- `third_party/DiligentCore`
- `third_party/zlib` (built statically and exported as `PetrolEngine::zlib`)

### External SDKs (not tracked)

- **Slang** — shader compiler SDK. Pass `-DSLANG_ROOT=<path>`, set the `SLANG_ROOT`
  environment variable, or unpack it into `third_party/slang/` (expects `include/`, `lib/`,
  `bin/`). Download from <https://github.com/shader-slang/slang/releases>.
- **FFmpeg** — shared development build. Pass `-DFFMPEG_ROOT=<path>`, set the `FFMPEG_ROOT`
  environment variable, or unpack it into `third_party/ffmpeg/` (expects `include/`, `lib/`,
  and `bin/` on Windows). Download a shared build from
  <https://www.gyan.dev/ffmpeg/builds/> or
  <https://github.com/BtbN/FFmpeg-Builds/releases>.
- **.NET SDK** — optional, required only when building the C# subsystem
  (`PETROL_ENABLE_CSHARP=ON`, default). RmlUi, FreeType and Coral are fetched automatically
  through CMake `FetchContent` when not provided locally.

## Building

Clone with submodules:

```bash
git clone --recursive https://github.com/<owner>/petrolengine-public.git
cd petrolengine-public
```

Configure and build:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSLANG_ROOT=/path/to/slang \
  -DFFMPEG_ROOT=/path/to/ffmpeg
cmake --build build
```

Run tests:

```bash
ctest --test-dir build --output-on-failure
```

Install the CMake SDK for external modules:

```bash
cmake --install build --prefix /path/to/install
```

External modules can then use:

```cmake
find_package(PetrolEngine REQUIRED)
target_link_libraries(my_module PRIVATE PetrolEngine::Engine)
```

Optional build switches: `-DPETROL_ENABLE_CSHARP=OFF` and `-DPETROL_ENABLE_RMLUI=OFF`
for minimal/headless configurations.

## Running

Common CLI options:

- `--list-modules` — list discovered dynamic C++ module manifests
- `--list-modes` — list discovered game modes (local and module-provided)
- `--list-mounts` — list detected game mounts
- `--mode <id|path>` — launch a specific game mode by id or manifest path
- `--module-dir <dir>` — add an extra search directory for dynamic modules
- `--csharp-overlay <dll>` — attach a C# overlay assembly to the active runtime
- `--language <lang>` — override automatic platform/OS language detection

## License

Licensed under the [MIT License](LICENSE). Third-party submodules and external SDKs
retain their own licenses.
