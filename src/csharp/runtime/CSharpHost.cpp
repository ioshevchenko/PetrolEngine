#include "CSharpHost.hpp"
#include "CoralRuntime.hpp"

#include <Coral/GC.hpp>
#include <Coral/HostInstance.hpp>
#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "core/Diagnostics/FrameProfiler.hpp"
#include "core/Manager/PackageManager.hpp"
#include "core/Math/Hash64.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "core/Package/MountManager.hpp"
#include "input/KeyboardController.hpp"
#include "input/InputSystem.hpp"
#include "world/Scene.hpp"

#ifdef PETROL_ENABLE_RMLUI
#include "rmlui/RmlUiHost.hpp"
#endif

namespace csharp {
    namespace {
        struct Vec3 {
            float x, y, z;
        };
        static_assert(sizeof(Vec3) == 12 && std::is_trivial_v<Vec3>);

        struct Quat {
            float x, y, z, w;
        };
        static_assert(sizeof(Quat) == 16 && std::is_trivial_v<Quat>);

        struct MountInfo {
            int32_t idSize;
            int32_t titleSize;
            int32_t installed;
            int32_t mounted;
            int32_t required;
        };

        struct ProfileSectionInfo {
            int32_t nameSize;
            int32_t categorySize;
            double lastMs;
            double avgMs;
            double maxMs;
            int32_t calls;
        };
        static_assert(std::is_trivial_v<ProfileSectionInfo>);

        template<class T>
        int32_t copyToBuffer(std::span<const T> values, T* output, int32_t capacity) {
            if (output && capacity > 0)
                std::copy_n(values.begin(), std::min(values.size(), static_cast<size_t>(capacity)), output);
            return static_cast<int32_t>(values.size());
        }

        render::Camera* activeCamera() {
            const auto* world = core::Scene::instance();
            if (!world || world->renderCameras().empty()) return nullptr;
            return world->renderCameras().front();
        }

        core::package::GameMountRegistry* gameMounts() {
            auto* packages = core::manager::PackageManager::instance();
            return packages ? packages->gameMounts() : nullptr;
        }

        std::string utf8Path(const std::filesystem::path& path) {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }

        std::string_view text(const char* bytes, int32_t size) {
            return bytes && size > 0 ? std::string_view(bytes, size) : std::string_view{};
        }

        constexpr size_t kMaxStorageFileBytes = 16 * 1024 * 1024;  // 16 MiB per file
        constexpr size_t kMaxStorageTotalBytes = 64 * 1024 * 1024; // 64 MiB per mode

        std::string sanitizeStorageId(std::string_view raw) {
            std::string out;
            out.reserve(raw.size());
            for (unsigned char ch : raw) {
                if (std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.') {
                    out.push_back(static_cast<char>(ch));
                } else {
                    out.push_back('_');
                }
            }
            if (out.empty() || out == "." || out == "..") return "default";
            return out;
        }

        // Validates and resolves a mode-relative storage path strictly inside `root`.
        // Rejects absolute paths, drive letters, `..` / `.` segments, NUL/control chars,
        // and symlinks escaping `root`.
        std::optional<std::filesystem::path> resolveStoragePath(
            const std::filesystem::path& root,
            std::string_view relPath) {
            if (root.empty() || relPath.empty() || relPath.size() > 512) return std::nullopt;
            if (relPath.front() == '/' || relPath.front() == '\\') return std::nullopt;

            std::filesystem::path cleanRel;
            size_t pos = 0;
            while (pos < relPath.size()) {
                size_t sep = relPath.find_first_of("/\\", pos);
                std::string_view seg = (sep == std::string_view::npos)
                    ? relPath.substr(pos)
                    : relPath.substr(pos, sep - pos);
                pos = (sep == std::string_view::npos) ? relPath.size() : sep + 1;
                if (seg.empty() || seg == "." || seg == "..") return std::nullopt;
                for (unsigned char ch : seg) {
                    if (ch < 0x20 || ch == ':' || ch == '<' || ch == '>' ||
                        ch == '"' || ch == '|' || ch == '?' || ch == '*') {
                        return std::nullopt;
                    }
                }
                cleanRel /= std::filesystem::path(std::u8string(seg.begin(), seg.end()));
            }
            if (cleanRel.empty()) return std::nullopt;

            std::error_code ec;
            const auto canonicalRoot = std::filesystem::weakly_canonical(root, ec);
            if (ec) return std::nullopt;
            const auto candidate = std::filesystem::weakly_canonical(canonicalRoot / cleanRel, ec);
            if (ec) return std::nullopt;

            auto rootIt = canonicalRoot.begin();
            auto candIt = candidate.begin();
            for (; rootIt != canonicalRoot.end(); ++rootIt, ++candIt) {
                if (candIt == candidate.end() || *candIt != *rootIt) return std::nullopt;
            }
            if (candIt == candidate.end()) return std::nullopt; // must not resolve to root itself
            return candidate;
        }

        size_t computeDirectoryBytes(const std::filesystem::path& root) {
            std::error_code ec;
            if (!std::filesystem::exists(root, ec)) return 0;
            size_t total = 0;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                     root, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (entry.is_regular_file(ec)) {
                    total += static_cast<size_t>(entry.file_size(ec));
                }
            }
            return total;
        }

        uint64_t keyHash(const input::Controller& keyboard, std::string_view key) {
            std::string name(key);
            for (char& ch : name) {
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            }
            const auto hash = core::math::Hash64::hashString(name, 0);
            if (keyboard.hasButton(hash)) return hash;
            return input::KeyboardController::scancodeHash(SDL_GetScancodeFromName(name.c_str()));
        }

        // Coral dispatch tables are process-wide. Hosts on the engine thread share
        // CoreCLR, with an independent, collectible assembly context per mode.
        struct ModeContext {
            explicit ModeContext(Coral::HostInstance& host)
                : host(host), context(host.CreateAssemblyLoadContext(nextName())) {}

            ~ModeContext() {
                if (context.GetContextId() == -1) return;
                host.UnloadAssemblyLoadContext(context);
                Coral::GC::Collect();
            }

            static std::string nextName() {
                static uint64_t next = 0;
                return "Petrol.Mode." + std::to_string(++next);
            }

            Coral::HostInstance& host;
            Coral::AssemblyLoadContext context;
            Coral::Type* bridge = nullptr;
        };
    }

    struct CSharpHost::State {
        explicit State(std::filesystem::path directory)
            : runtimeDirectory(std::filesystem::absolute(std::move(directory)).lexically_normal()) {}

        template<class Callback>
        static auto nativeCall(Callback callback) noexcept -> std::invoke_result_t<Callback, State&> {
            using Result = std::invoke_result_t<Callback, State&>;
            // Only a lifecycle callback in this thread can access engine state.
            if (active) {
                try {
                    return callback(*active);
                } catch (const std::exception& error) {
                    std::cerr << "[C#] " << error.what() << '\n';
                } catch (...) {
                    std::cerr << "[C#] Native call failed\n";
                }
            }
            if constexpr (!std::is_void_v<Result>) return Result{};
        }

        // Lets a managed callback invoked outside a lifecycle hook (e.g. an RmlUi click
        // listener) reach the same native-call entry points as the mode hooks.
        template<class Callback>
        static void withActive(State* state, Callback&& callback) {
            struct Scope {
                State* previous;
                ~Scope() { active = previous; }
            } scope{std::exchange(active, state)};
            callback();
        }

        std::shared_ptr<GameObject> resolve(uint64_t handle) {
            auto found = units.find(handle);
            if (found == units.end()) return {};
            auto unit = found->second.lock();
            if (unit && !unit->isDead()) return unit;
            units.erase(found);
            return {};
        }

        static uint32_t nextGeneration() {
            static std::atomic<uint32_t> next{1};
            return next++;
        }

        uint64_t expose(const std::shared_ptr<GameObject>& unit) {
            // The engine ID identifies the object. A fresh generation after reset
            // or reload prevents stale wrappers from resolving in a later session.
            const auto handle = (uint64_t{generation} << 32) | static_cast<uint32_t>(unit->id());
            units.try_emplace(handle, unit);
            return handle;
        }

        void resetHandles() {
            units.clear();
            generation = nextGeneration();
        }

        void closeUiDocuments() {
#ifdef PETROL_ENABLE_RMLUI
            if (auto* host = rmlui::RmlUiHost::active()) {
                // The managed mode owns the input mode while loaded; do not leave the host
                // blocking game input after a reload/shutdown.
                host->setInputMode(rmlui::UiInputMode::Passthrough);
                for (const uint64_t docId : uiDocuments) host->closeDocument(docId);
            }
            uiDocuments.clear();
#endif
        }

        static void bind(Coral::ManagedAssembly& api) {
            const auto add = [&api](std::string_view name, auto function) {
                api.AddInternalCall("Petrol.Native", name, reinterpret_cast<void*>(+function));
            };
            add("LogNative", [](const char* bytes, int32_t size) {
                nativeCall([&](State&) { std::cout << "[C#] " << text(bytes, size) << '\n'; });
            });
            add("RequestReloadNative", [] {
                nativeCall([](State& state) { state.reloadRequested = true; });
            });
            add("RequestQuitNative", [] {
                nativeCall([](State& state) { state.quitRequested = true; });
            });
            add("SetMouseCaptureNative", [](int32_t capture) {
                nativeCall([capture](State&) {
                    if (auto* system = input::InputSystem::instance())
                        system->setWantMouseCapture(capture != 0);
                });
            });
            add("SpawnNative", [](const char* bytes, int32_t size, Vec3 pos) {
                return nativeCall([&](State& state) -> uint64_t {
                    auto* world = core::Scene::instance();
                    const auto path = text(bytes, size);
                    if (!world || path.empty()) return 0;
                    // The string overload preserves mount:// URIs and path-based loaders;
                    // plain legacy names still dispatch through the Idstring loader path.
                    auto* unit = world->spawnAsset(std::string(path), {pos.x, pos.y, pos.z},
                                                   core::math::Quaternion::identity());
                    if (!unit || unit->isDead()) return 0;
                    return state.expose(unit->shared_from_this());
                });
            });
            add("LoadSceneNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    auto* world = core::Scene::instance();
                    const auto path = std::string(text(bytes, size));
                    if (!world || path.empty()) return 0;
                    const auto before = world->unitManager()->getUnits().size();
                    world->load(path, true);
                    return world->unitManager()->getUnits().size() > before ? 1 : 0;
                });
            });
            add("IsAliveNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t { return bool(state.resolve(handle)); });
            });
            add("DestroyNative", [](uint64_t handle) {
                nativeCall([&](State& state) {
                    if (auto* world = core::Scene::instance()) {
                        if (const auto unit = state.resolve(handle)) world->requestUnitDeletion(unit.get());
                    }
                    state.units.erase(handle);
                });
            });
            add("GetAllHandlesNative", [](uint64_t* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto* world = core::Scene::instance();
                    if (!world) return 0;
                    if (!output) {
                        std::erase_if(state.units, [](const auto& entry) {
                            const auto unit = entry.second.lock();
                            return !unit || unit->isDead();
                        });
                    }
                    int32_t count = 0;
                    for (const auto& unit : world->unitManager()->getUnits()) {
                        if (!unit || unit->isDead()) continue;
                        if (output && count < capacity) output[count] = state.expose(unit);
                        ++count;
                    }
                    return count;
                });
            });
            add("GetNameNative", [](uint64_t handle, char* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) {
                        const auto name = unit->getName().s();
                        return copyToBuffer(std::span<const char>(name.data(), name.size()), output, capacity);
                    }
                    return 0;
                });
            });
            add("GetPositionNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> Vec3 {
                    if (const auto unit = state.resolve(handle)) {
                        const auto pos = unit->getPosition();
                        return {pos.x, pos.y, pos.z};
                    }
                    return {};
                });
            });
            add("SetPositionNative", [](uint64_t handle, Vec3 pos) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle)) unit->setPosition({pos.x, pos.y, pos.z});
                });
            });
            add("GetRotationNative", [](uint64_t handle, Quat* output) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle)) {
                        const auto rot = unit->getRotation();
                        *output = {rot.x, rot.y, rot.z, rot.w};
                    }
                });
            });
            add("SetRotationNative", [](uint64_t handle, const Quat* rotation) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle))
                        unit->setRotation({rotation->x, rotation->y, rotation->z, rotation->w});
                });
            });
            add("GetMeshCountNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) return static_cast<int32_t>(unit->getMeshes().size());
                    return 0;
                });
            });
            add("IsVisibleNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) return unit->isVisible() ? 1 : 0;
                    return 0;
                });
            });
            add("SetVisibleNative", [](uint64_t handle, int32_t visible) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle)) unit->setVisible(visible != 0);
                });
            });
            add("GetNodeCountNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    int32_t count = 0;
                    auto walk = [&](auto&& self, const SceneNode& node) -> void {
                        for (const auto& child : node.children()) {
                            if (!child) continue;
                            ++count;
                            self(self, *child);
                        }
                    };
                    walk(walk, *unit);
                    return count;
                });
            });
            add("GetNodeInfoNative", [](uint64_t handle, int32_t targetIndex,
                                        int32_t* depthOut, int32_t* visibleOut,
                                        char* nameOut, int32_t nameCapacity) {
                return nativeCall([&](State& state) -> int32_t {
                    if (targetIndex < 0) return -1;
                    const auto unit = state.resolve(handle);
                    if (!unit) return -1;
                    int32_t current = 0;
                    const SceneNode* found = nullptr;
                    int32_t foundDepth = 0;
                    auto walk = [&](auto&& self, const SceneNode& node, int32_t depth) -> void {
                        for (const auto& child : node.children()) {
                            if (!child || found) continue;
                            if (current == targetIndex) {
                                found = child.get();
                                foundDepth = depth;
                                return;
                            }
                            ++current;
                            self(self, *child, depth + 1);
                        }
                    };
                    walk(walk, *unit, 0);
                    if (!found) return -1;
                    if (depthOut) *depthOut = foundDepth;
                    if (visibleOut) *visibleOut = found->isVisible() ? 1 : 0;
                    const std::string name = found->getName().s();
                    return copyToBuffer(std::span<const char>(name.data(), name.size()),
                                        nameOut, nameCapacity);
                });
            });
            add("SetNodeVisibleNative", [](uint64_t handle, const char* bytes, int32_t size, int32_t visible) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle)) {
                        const std::string str(text(bytes, size));
                        auto* object = unit->getObject(core::Idstring{str});
                        if (!object && str.size() == 16) {
                            uint64_t parsed = 0;
                            bool hexOk = true;
                            for (const char c : str) {
                                parsed <<= 4;
                                if (c >= '0' && c <= '9') parsed |= static_cast<uint64_t>(c - '0');
                                else if (c >= 'a' && c <= 'f') parsed |= static_cast<uint64_t>(c - 'a' + 10);
                                else if (c >= 'A' && c <= 'F') parsed |= static_cast<uint64_t>(c - 'A' + 10);
                                else { hexOk = false; break; }
                            }
                            if (hexOk)
                                object = unit->getObject(core::Idstring(core::math::Hash64::swapBytes(parsed)));
                        }
                        if (object) object->setVisible(visible != 0);
                    }
                });
            });
            add("PlayStateNative", [](uint64_t handle, const char* bytes, int32_t size) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return unit->animStateMachine().playState(core::Idstring(std::string(text(bytes, size))).raw_hash()) != 0;
                    return 0;
                });
            });
            add("PlayStateHashNative", [](uint64_t handle, uint64_t hash) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) return unit->animStateMachine().playState(hash) != 0;
                    return 0;
                });
            });
            add("PlayRedirectNative", [](uint64_t handle, const char* bytes, int32_t size) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) {
                        const std::string str(text(bytes, size));
                        if (unit->animStateMachine().playRedirect(core::Idstring(str).raw_hash()) != 0)
                            return 1;
                        if (str.size() == 16) {
                            uint64_t parsed = 0;
                            bool hexOk = true;
                            for (const char c : str) {
                                parsed <<= 4;
                                if (c >= '0' && c <= '9') parsed |= static_cast<uint64_t>(c - '0');
                                else if (c >= 'a' && c <= 'f') parsed |= static_cast<uint64_t>(c - 'a' + 10);
                                else if (c >= 'A' && c <= 'F') parsed |= static_cast<uint64_t>(c - 'A' + 10);
                                else { hexOk = false; break; }
                            }
                            if (hexOk)
                                return unit->animStateMachine().playRedirect(core::math::Hash64::swapBytes(parsed)) != 0 ? 1 : 0;
                        }
                    }
                    return 0;
                });
            });
            add("IsAnimatorEnabledNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return unit->animStateMachine().enabled() ? 1 : 0;
                    return 0;
                });
            });
            add("SetAnimatorEnabledNative", [](uint64_t handle, int32_t enabled) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle))
                        unit->animStateMachine().setEnabled(enabled != 0);
                });
            });
            add("StopAnimatorNative", [](uint64_t handle) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle))
                        unit->animStateMachine().stop();
                });
            });
            add("GetActiveSegmentCountNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return static_cast<int32_t>(unit->animStateMachine().activeSegments().size());
                    return 0;
                });
            });
            add("GetActiveSegmentInfoNative", [](uint64_t handle, int32_t index,
                                                 uint64_t* stateHashOut, float* elapsedOut,
                                                 float* speedOut, int32_t* loopingOut,
                                                 char* segNameOut, int32_t segNameCap,
                                                 char* stateNameOut, int32_t stateNameCap,
                                                 int32_t* segSizeOut, int32_t* stateSizeOut) {
                return nativeCall([&](State& state) -> int32_t {
                    if (index < 0) return 0;
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    const auto segs = unit->animStateMachine().activeSegments();
                    if (static_cast<size_t>(index) >= segs.size()) return 0;
                    const auto& seg = segs[static_cast<size_t>(index)];
                    if (stateHashOut) *stateHashOut = seg.stateHash;
                    if (elapsedOut) *elapsedOut = seg.elapsed;
                    if (speedOut) *speedOut = seg.speed;
                    if (loopingOut) *loopingOut = seg.looping ? 1 : 0;
                    const std::string segName = core::Idstring(seg.segmentHash).s();
                    const std::string stName = seg.stateName.empty()
                        ? core::Idstring(seg.stateHash).s()
                        : seg.stateName;
                    if (segSizeOut) *segSizeOut = copyToBuffer(
                        std::span<const char>(segName.data(), segName.size()), segNameOut, segNameCap);
                    if (stateSizeOut) *stateSizeOut = copyToBuffer(
                        std::span<const char>(stName.data(), stName.size()), stateNameOut, stateNameCap);
                    return 1;
                });
            });
            add("GetAnimatorGlobalCountNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return static_cast<int32_t>(unit->animStateMachine().globalVariables().size());
                    return 0;
                });
            });
            add("GetAnimatorGlobalInfoNative", [](uint64_t handle, int32_t index,
                                                  float* valueOut, char* nameOut, int32_t nameCap) {
                return nativeCall([&](State& state) -> int32_t {
                    if (index < 0) return -1;
                    const auto unit = state.resolve(handle);
                    if (!unit) return -1;
                    const auto globals = unit->animStateMachine().globalVariables();
                    if (static_cast<size_t>(index) >= globals.size()) return -1;
                    const auto& [hash, val] = globals[static_cast<size_t>(index)];
                    if (valueOut) *valueOut = val;
                    const std::string name = core::Idstring(hash).s();
                    return copyToBuffer(std::span<const char>(name.data(), name.size()), nameOut, nameCap);
                });
            });
            add("GetAnimatorRedirectCountNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return static_cast<int32_t>(unit->animStateMachine().availableRedirects().size());
                    return 0;
                });
            });
            add("GetAnimatorRedirectNameNative", [](uint64_t handle, int32_t index,
                                                    char* nameOut, int32_t nameCap) {
                return nativeCall([&](State& state) -> int32_t {
                    if (index < 0) return -1;
                    const auto unit = state.resolve(handle);
                    if (!unit) return -1;
                    const auto redirects = unit->animStateMachine().availableRedirects();
                    if (static_cast<size_t>(index) >= redirects.size()) return -1;
                    const std::string name = core::Idstring(redirects[static_cast<size_t>(index)]).s();
                    return copyToBuffer(std::span<const char>(name.data(), name.size()), nameOut, nameCap);
                });
            });
            add("SetVarNative", [](uint64_t handle, const char* bytes, int32_t size, float value) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle))
                        return unit->animStateMachine().setGlobal(std::string(text(bytes, size)), value);
                    return 0;
                });
            });
            add("GetStatesNative", [](uint64_t handle, uint64_t* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) {
                        const auto states = unit->animStateMachine().stateNames();
                        return copyToBuffer(std::span<const uint64_t>(states), output, capacity);
                    }
                    return 0;
                });
            });
            add("GetStateNameNative", [](uint64_t handle, uint64_t stateHash, char* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    if (const auto unit = state.resolve(handle)) {
                        const auto name = unit->animStateMachine().stateName(stateHash);
                        return copyToBuffer(std::span<const char>(name.data(), name.size()), output, capacity);
                    }
                    return 0;
                });
            });
            add("SetCameraTransformNative", [](Vec3 position, const Quat* rotation) {
                nativeCall([&](State&) {
                    if (auto* camera = activeCamera()) {
                        camera->setPosition({position.x, position.y, position.z});
                        camera->setRotation({rotation->x, rotation->y, rotation->z, rotation->w});
                    }
                });
            });
            add("SetCameraFovNative", [](float fov) {
                nativeCall([&](State&) {
                    if (std::isfinite(fov) && fov > 0 && fov < 180) {
                        if (auto* camera = activeCamera()) camera->setFov(fov);
                    }
                });
            });
            add("GetCameraPositionNative", [] {
                return nativeCall([](State&) -> Vec3 {
                    if (const auto* camera = activeCamera()) {
                        const auto pos = camera->position();
                        return {pos.x, pos.y, pos.z};
                    }
                    return {};
                });
            });
            add("GetMouseDeltaNative", [] {
                return nativeCall([](State&) -> Vec3 {
                    const auto* system = input::InputSystem::instance();
                    const auto* mouse = system ? system->mouse() : nullptr;
                    if (!mouse) return {};
                    const auto delta = mouse->axis(0);
                    return {delta.x, delta.y, delta.z};
                });
            });
            add("IsKeyDownNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* system = input::InputSystem::instance();
                    const auto* keyboard = system ? system->keyboard() : nullptr;
                    return keyboard && size > 0 && keyboard->down(keyHash(*keyboard, text(bytes, size)));
                });
            });
            add("IsKeyPressedNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* system = input::InputSystem::instance();
                    const auto* keyboard = system ? system->keyboard() : nullptr;
                    return keyboard && size > 0 && keyboard->pressed(keyHash(*keyboard, text(bytes, size)));
                });
            });
            add("GetMountCountNative", [] {
                return nativeCall([](State& state) -> int32_t {
                    state.mountSnapshot.clear();
                    if (const auto* registry = gameMounts()) state.mountSnapshot = registry->listMounts();
                    return static_cast<int32_t>(state.mountSnapshot.size());
                });
            });
            add("GetMountInfoNative", [](int32_t index, MountInfo* info, char* id, char* title) {
                return nativeCall([&](State& state) -> int32_t {
                    if (!info || index < 0 || static_cast<size_t>(index) >= state.mountSnapshot.size()) return 0;
                    const auto& mount = state.mountSnapshot[index];
                    if (id) std::copy(mount.id.begin(), mount.id.end(), id);
                    if (title) std::copy(mount.title.begin(), mount.title.end(), title);
                    *info = {static_cast<int32_t>(mount.id.size()), static_cast<int32_t>(mount.title.size()),
                             mount.installed, mount.mounted, mount.required};
                    return 1;
                });
            });
            add("IsMountInstalledNative", [](const char* id, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* registry = gameMounts();
                    return registry && registry->isInstalled(text(id, size));
                });
            });
            add("IsMountMountedNative", [](const char* id, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* registry = gameMounts();
                    return registry && registry->sourceFor(text(id, size));
                });
            });
            add("EnableMountNative", [](const char* id, int32_t size, int32_t priority) {
                return nativeCall([&](State&) -> int32_t {
                    auto* registry = gameMounts();
                    return registry && registry->enableMount(text(id, size), priority);
                });
            });
            add("DisableMountNative", [](const char* id, int32_t size) {
                return nativeCall([&](State&) -> int32_t {
                    auto* registry = gameMounts();
                    return registry && registry->disableMount(text(id, size));
                });
            });
            add("MountHasAssetNative", [](const char* id, int32_t idSize, const char* path, int32_t pathSize,
                                         const char* ext, int32_t extSize) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* registry = gameMounts();
                    if (!registry) return 0;
                    const auto source = registry->sourceFor(text(id, idSize));
                    if (!source) return 0;
                    return source->has(core::math::Hash64::hashString(std::string(text(path, pathSize)), 0),
                                       core::math::Hash64::hashString(std::string(text(ext, extSize)), 0));
                });
            });
            add("MountReadBytesNative", [](const char* id, int32_t idSize, const char* path, int32_t pathSize,
                                           const char* ext, int32_t extSize, uint8_t* output, int32_t capacity) {
                return nativeCall([&](State&) -> int32_t {
                    const auto* registry = gameMounts();
                    if (!registry) return -1;
                    const auto data = registry->readFrom(text(id, idSize),
                        core::math::Hash64::hashString(std::string(text(path, pathSize)), 0),
                        core::math::Hash64::hashString(std::string(text(ext, extSize)), 0));
                    if (!data) return -1;
                    const auto bytes = data->bytes();
                    if (bytes.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) return -1;
                    return copyToBuffer(bytes, output, capacity);
                });
            });
            add("ResolveResourceNative", [](const char* path, int32_t pathSize,
                                            const char* extension, int32_t extensionSize,
                                            char* output, int32_t capacity) {
                return nativeCall([&](State&) -> int32_t {
                    auto* packages = core::manager::PackageManager::instance();
                    if (!packages) return -1;
                    auto* mounts = packages->mountManager();
                    if (!mounts) return -1;
                    const auto resolved = mounts->resolve(
                        text(path, pathSize), text(extension, extensionSize), {});
                    if (!resolved.found()) return 0;
                    const std::string uri = resolved.identity.canonicalUri();
                    if (uri.empty()) return 0;
                    return copyToBuffer(
                        std::span<const char>(uri.data(), uri.size()), output, capacity);
                });
            });
            add("LoadUiDocumentNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State& state) -> uint64_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host) return 0;
                    const auto path = text(bytes, size);
                    if (path.empty()) return 0;
                    const uint64_t docId = host->loadDocument(std::string(path));
                    if (docId != 0) state.uiDocuments.insert(docId);
                    return docId;
#else
                    (void)bytes;
                    (void)size;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("LoadUiFromStringNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State& state) -> uint64_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host) return 0;
                    const auto rml = text(bytes, size);
                    if (rml.empty()) return 0;
                    const uint64_t docId = host->loadDocumentFromMemory(std::string(rml));
                    if (docId != 0) state.uiDocuments.insert(docId);
                    return docId;
#else
                    (void)bytes;
                    (void)size;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("CloseUiDocumentNative", [](uint64_t docId) {
                nativeCall([&](State& state) {
#ifdef PETROL_ENABLE_RMLUI
                    state.uiDocuments.erase(docId);
                    if (auto* host = rmlui::RmlUiHost::active()) host->closeDocument(docId);
#else
                    (void)docId;
                    (void)state;
#endif
                });
            });
            add("SetUiTextNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                      const char* textBytes, int32_t textSize) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    return host->setElementText(docId, std::string(text(elementBytes, elementSize)),
                                                std::string(text(textBytes, textSize))) ? 1 : 0;
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)textBytes;
                    (void)textSize;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("SetUiInnerRmlNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                          const char* rmlBytes, int32_t rmlSize) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    return host->setElementInnerRml(docId, std::string(text(elementBytes, elementSize)),
                                                    std::string(text(rmlBytes, rmlSize))) ? 1 : 0;
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)rmlBytes;
                    (void)rmlSize;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("SetUiVisibleNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                         int32_t visible) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    return host->setElementVisible(docId, std::string(text(elementBytes, elementSize)),
                                                   visible != 0) ? 1 : 0;
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)visible;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("SetUiClassNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                       const char* classBytes, int32_t classSize, int32_t enabled) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    return host->setElementClass(docId, std::string(text(elementBytes, elementSize)),
                                                 std::string(text(classBytes, classSize)),
                                                 enabled != 0) ? 1 : 0;
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)classBytes;
                    (void)classSize;
                    (void)enabled;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("GetUiValueNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                       char* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    const std::string value = host->getElementValue(
                        docId, std::string(text(elementBytes, elementSize)));
                    return copyToBuffer(std::span<const char>(value.data(), value.size()),
                                        output, capacity);
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)output;
                    (void)capacity;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("SetUiValueNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                       const char* valueBytes, int32_t valueSize) {
                return nativeCall([&](State& state) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !state.uiDocuments.contains(docId)) return 0;
                    return host->setElementValue(docId, std::string(text(elementBytes, elementSize)),
                                                 std::string(text(valueBytes, valueSize))) ? 1 : 0;
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)valueBytes;
                    (void)valueSize;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("OnUiClickNative", [](uint64_t docId, const char* elementBytes, int32_t elementSize,
                                      uint64_t token, void* callback) {
                return nativeCall([&](State& state) -> uint64_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host || !callback || !state.uiDocuments.contains(docId)) return 0;
                    using ClickCallback = void (*)(uint64_t);
                    const auto invoke = reinterpret_cast<ClickCallback>(callback);
                    return host->onClick(docId, std::string(text(elementBytes, elementSize)),
                        [statePtr = &state, invoke, token] {
                            if (!invoke) return;
                            withActive(statePtr, [&] { invoke(token); });
                        });
#else
                    (void)docId;
                    (void)elementBytes;
                    (void)elementSize;
                    (void)token;
                    (void)callback;
                    (void)state;
                    return 0;
#endif
                });
            });
            add("OffUiClickNative", [](uint64_t clickId) {
                return nativeCall([&](State&) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    auto* host = rmlui::RmlUiHost::active();
                    if (!host) return 0;
                    return host->offClick(clickId) ? 1 : 0;
#else
                    (void)clickId;
                    return 0;
#endif
                });
            });
            add("SetUiInputModeNative", [](int32_t mode) {
                nativeCall([&](State&) {
#ifdef PETROL_ENABLE_RMLUI
                    if (auto* host = rmlui::RmlUiHost::active()) {
                        switch (mode) {
                            case static_cast<int32_t>(rmlui::UiInputMode::Interactive):
                                host->setInputMode(rmlui::UiInputMode::Interactive);
                                break;
                            case static_cast<int32_t>(rmlui::UiInputMode::Modal):
                                host->setInputMode(rmlui::UiInputMode::Modal);
                                break;
                            default:
                                host->setInputMode(rmlui::UiInputMode::Passthrough);
                                break;
                        }
                    }
#else
                    (void)mode;
#endif
                });
            });
            add("GetUiInputModeNative", [] {
                return nativeCall([](State&) -> int32_t {
#ifdef PETROL_ENABLE_RMLUI
                    if (const auto* host = rmlui::RmlUiHost::active())
                        return static_cast<int32_t>(host->inputMode());
                    return static_cast<int32_t>(rmlui::UiInputMode::Passthrough);
#else
                    return static_cast<int32_t>(0);
#endif
                });
            });
            add("GetProfileSectionCountNative", [] {
                return nativeCall([](State& state) -> int32_t {
                    state.profileSnapshot = core::diag::FrameProfiler::instance().snapshot().sections;
                    return static_cast<int32_t>(state.profileSnapshot.size());
                });
            });
            add("GetProfileSectionNative", [](int32_t index, ProfileSectionInfo* info,
                                              char* nameOut, int32_t nameCapacity,
                                              char* categoryOut, int32_t categoryCapacity) {
                return nativeCall([&](State& state) -> int32_t {
                    if (!info || index < 0 || static_cast<size_t>(index) >= state.profileSnapshot.size())
                        return 0;
                    const auto& section = state.profileSnapshot[static_cast<size_t>(index)];
                    if (nameOut && nameCapacity > 0)
                        std::copy_n(section.name.begin(),
                                    std::min(section.name.size(), static_cast<size_t>(nameCapacity)),
                                    nameOut);
                    if (categoryOut && categoryCapacity > 0)
                        std::copy_n(section.category.begin(),
                                    std::min(section.category.size(), static_cast<size_t>(categoryCapacity)),
                                    categoryOut);
                    *info = {static_cast<int32_t>(section.name.size()),
                             static_cast<int32_t>(section.category.size()),
                             section.lastMs, section.avgMs, section.maxMs,
                             static_cast<int32_t>(section.calls)};
                    return 1;
                });
            });
            add("GetProfileFrameStatsNative", [](double* lastMs, double* avgMs, double* maxMs) {
                nativeCall([&](State&) {
                    const auto snapshot = core::diag::FrameProfiler::instance().snapshot();
                    if (lastMs) *lastMs = snapshot.frameLastMs;
                    if (avgMs) *avgMs = snapshot.frameAvgMs;
                    if (maxMs) *maxMs = snapshot.frameMaxMs;
                });
            });
            add("StorageExistsNative", [](const char* path, int32_t pathSize) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto resolved = resolveStoragePath(state.effectiveStorageRoot(), text(path, pathSize));
                    if (!resolved) return 0;
                    std::error_code ec;
                    return std::filesystem::is_regular_file(*resolved, ec) && !ec ? 1 : 0;
                });
            });
            add("StorageReadBytesNative", [](const char* path, int32_t pathSize,
                                             uint8_t* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto resolved = resolveStoragePath(state.effectiveStorageRoot(), text(path, pathSize));
                    if (!resolved) return -1;
                    std::error_code ec;
                    if (!std::filesystem::is_regular_file(*resolved, ec) || ec) return -1;
                    const auto sz = std::filesystem::file_size(*resolved, ec);
                    if (ec || sz > kMaxStorageFileBytes || sz > static_cast<uintmax_t>(std::numeric_limits<int32_t>::max()))
                        return -1;
                    const auto count = static_cast<size_t>(sz);
                    if (output && capacity > 0 && count > 0) {
                        std::ifstream in(*resolved, std::ios::binary);
                        if (!in) return -1;
                        const auto toRead = std::min(count, static_cast<size_t>(capacity));
                        in.read(reinterpret_cast<char*>(output), static_cast<std::streamsize>(toRead));
                        if (!in && !in.eof()) return -1;
                    }
                    return static_cast<int32_t>(count);
                });
            });
            add("StorageWriteBytesNative", [](const char* path, int32_t pathSize,
                                              const uint8_t* data, int32_t dataSize) {
                return nativeCall([&](State& state) -> int32_t {
                    if (dataSize < 0 || static_cast<size_t>(dataSize) > kMaxStorageFileBytes) return 0;
                    if (dataSize > 0 && !data) return 0;
                    const auto root = state.effectiveStorageRoot();
                    const auto resolved = resolveStoragePath(root, text(path, pathSize));
                    if (!resolved) return 0;

                    std::error_code ec;
                    const size_t existingSize = std::filesystem::is_regular_file(*resolved, ec) && !ec
                        ? static_cast<size_t>(std::filesystem::file_size(*resolved, ec))
                        : 0;
                    const size_t currentTotal = computeDirectoryBytes(root);
                    const size_t projectedTotal = (currentTotal >= existingSize ? currentTotal - existingSize : 0)
                        + static_cast<size_t>(dataSize);
                    if (projectedTotal > kMaxStorageTotalBytes) return 0;

                    std::filesystem::create_directories(resolved->parent_path(), ec);
                    if (ec) return 0;

                    auto tmpPath = *resolved;
                    tmpPath += ".tmp";
                    {
                        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
                        if (!out) return 0;
                        if (dataSize > 0) {
                            out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(dataSize));
                        }
                        out.flush();
                        if (!out) {
                            std::filesystem::remove(tmpPath, ec);
                            return 0;
                        }
                    }
                    std::filesystem::rename(tmpPath, *resolved, ec);
                    if (ec) {
                        std::filesystem::remove(tmpPath, ec);
                        return 0;
                    }
                    return 1;
                });
            });
            add("StorageDeleteNative", [](const char* path, int32_t pathSize) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto resolved = resolveStoragePath(state.effectiveStorageRoot(), text(path, pathSize));
                    if (!resolved) return 0;
                    std::error_code ec;
                    if (!std::filesystem::is_regular_file(*resolved, ec) || ec) return 0;
                    return std::filesystem::remove(*resolved, ec) && !ec ? 1 : 0;
                });
            });
            api.UploadInternalCalls();
        }

        std::unique_ptr<ModeContext> load() {
            auto loaded = std::make_unique<ModeContext>(runtime->host);
            if (loaded->context.GetContextId() == -1) throw std::runtime_error("Could not create a Coral load context");
            const auto apiPath = validateManagedAssemblyPath(runtimeDirectory / "Petrol.Api.dll", runtimeDirectory);
            auto& api = loaded->context.LoadAssembly(utf8Path(apiPath));
            if (api.GetLoadStatus() != Coral::AssemblyLoadStatus::Success)
                throw std::runtime_error("Could not load Petrol.Api.dll");
            auto& bridge = api.GetLocalType("Petrol.ModeHost");
            if (!bridge) throw std::runtime_error("Petrol.Api.dll is missing its mode host");
            bind(api);
            Coral::ScopedString path = Coral::String::New(utf8Path(assembly));
            if (bridge.InvokeStaticMethod<int32_t>("Initialize", static_cast<Coral::String>(path)) != 1)
                throw std::runtime_error("Could not initialize C# mode " + utf8Path(assembly));
            loaded->bridge = &bridge;
            return loaded;
        }

        template<class... Args>
        void invoke(std::string_view hook, Args... args) {
            if (!mode) return;
            struct ActiveScope {
                State* previous;
                ~ActiveScope() { active = previous; }
            } scope{std::exchange(active, this)};
            mode->bridge->InvokeStaticMethod(hook, std::move(args)...);
        }

        void unloadMode() {
            invoke("OnShutdown");
            closeUiDocuments();
            if (auto* system = input::InputSystem::instance())
                system->setWantMouseCapture(false);
            resetHandles();
            reloadRequested = false;
            mode.reset();
        }

        std::filesystem::path effectiveStorageRoot() const {
            if (!storageRoot.empty()) return storageRoot;
            const std::string stem = assembly.empty() ? "default" : sanitizeStorageId(assembly.stem().string());
            return runtimeDirectory / "user_data" / stem;
        }

        static thread_local State* active;
        std::filesystem::path runtimeDirectory;
        std::filesystem::path storageRoot;
        std::filesystem::path assembly;
        std::shared_ptr<CoralRuntime> runtime;
        std::unique_ptr<ModeContext> mode;
        std::unordered_map<uint64_t, std::weak_ptr<GameObject>> units;
#ifdef PETROL_ENABLE_RMLUI
        std::unordered_set<uint64_t> uiDocuments;
#endif
        std::vector<core::package::GameMountRegistry::Status> mountSnapshot;
        std::vector<core::diag::ProfileSectionSnapshot> profileSnapshot;
        uint32_t generation = nextGeneration();
        double fixedAccumulator = 0;
        bool reloadRequested = false;
        bool quitRequested = false;
    };

    thread_local CSharpHost::State* CSharpHost::State::active = nullptr;

    CSharpHost::CSharpHost(std::filesystem::path runtimeDirectory)
        : m_state(std::make_unique<State>(std::move(runtimeDirectory))) {}

    CSharpHost::~CSharpHost() { shutdown(); }

    void CSharpHost::setStorageRoot(std::filesystem::path storageRoot) {
        m_state->storageRoot = std::move(storageRoot);
    }

    void CSharpHost::start(const std::filesystem::path& assembly) {
        if (m_state->mode) throw std::logic_error("C# mode already started");
        m_state->assembly = validateManagedAssemblyPath(assembly);
        m_state->runtime = acquireCoralRuntime(m_state->runtimeDirectory);
        m_state->mode = m_state->load();
        m_state->invoke("OnStart");
    }

    bool CSharpHost::reloadAssembly() {
        if (!m_state->mode) return false;
        PETROL_PROFILE_SCOPE("CSharp::reload");
        std::unique_ptr<ModeContext> replacement;
        try {
            replacement = m_state->load();
        } catch (const std::exception& error) {
            std::cerr << "[C#] Reload failed: " << error.what() << '\n';
            return false;
        }
        m_state->unloadMode();
        m_state->mode = std::move(replacement);
        m_state->invoke("OnStart");
        return true;
    }

    void CSharpHost::processReloadRequest() {
        if (std::exchange(m_state->reloadRequested, false)) (void)reloadAssembly();
    }

    void CSharpHost::advanceFixedUpdates(float dt) {
        PETROL_PROFILE_SCOPE("CSharp::fixedUpdate");
        constexpr double fixedDt = 1.0 / 60.0;
        constexpr int maxSteps = 5;
        if (std::isfinite(dt))
            m_state->fixedAccumulator += std::clamp<double>(dt, 0, fixedDt * maxSteps);
        for (int step = 0; step < maxSteps && m_state->fixedAccumulator >= fixedDt; ++step) {
            m_state->invoke("OnFixedUpdate", static_cast<float>(fixedDt));
            m_state->fixedAccumulator -= fixedDt;
        }
    }

    void CSharpHost::update(float dt) {
        PETROL_PROFILE_SCOPE("CSharp::update");
        m_state->invoke("OnUpdate", dt);
    }
    void CSharpHost::lateUpdate(float dt) {
        PETROL_PROFILE_SCOPE("CSharp::lateUpdate");
        m_state->invoke("OnLateUpdate", dt);
    }

    void CSharpHost::sessionReset() {
        m_state->closeUiDocuments();
        if (auto* system = input::InputSystem::instance())
            system->setWantMouseCapture(false);
        m_state->resetHandles();
        m_state->fixedAccumulator = 0;
        m_state->invoke("OnSessionReset");
    }

    bool CSharpHost::quitRequested() const {
        return m_state->quitRequested;
    }

    void CSharpHost::shutdown() {
        m_state->unloadMode();
        m_state->runtime.reset();
        m_state->fixedAccumulator = 0;
    }
}
