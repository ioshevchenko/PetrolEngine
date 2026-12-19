#include "CSharpHost.hpp"
#include "CoralRuntime.hpp"

#include <Coral/GC.hpp>
#include <Coral/HostInstance.hpp>
#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <atomic>
#include <cmath>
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
                    const core::Idstring name{std::string(path)};
                    auto* unit = world->spawnAsset(name, {pos.x, pos.y, pos.z},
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
            add("SetNodeVisibleNative", [](uint64_t handle, const char* bytes, int32_t size, int32_t visible) {
                nativeCall([&](State& state) {
                    if (const auto unit = state.resolve(handle)) {
                        const core::Idstring name{std::string(text(bytes, size))};
                        if (auto* object = unit->getObject(name)) object->setVisible(visible != 0);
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
                    if (const auto unit = state.resolve(handle))
                        return unit->animStateMachine().playRedirect(core::Idstring(std::string(text(bytes, size))).raw_hash()) != 0;
                    return 0;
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
            api.UploadInternalCalls();
        }

        std::unique_ptr<ModeContext> load() {
            auto loaded = std::make_unique<ModeContext>(runtime->host);
            if (loaded->context.GetContextId() == -1) throw std::runtime_error("Could not create a Coral load context");
            auto& api = loaded->context.LoadAssembly(utf8Path(runtimeDirectory / "Petrol.Api.dll"));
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

        static thread_local State* active;
        std::filesystem::path runtimeDirectory;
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

    void CSharpHost::start(const std::filesystem::path& assembly) {
        if (m_state->mode) throw std::logic_error("C# mode already started");
        m_state->assembly = std::filesystem::absolute(assembly);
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
