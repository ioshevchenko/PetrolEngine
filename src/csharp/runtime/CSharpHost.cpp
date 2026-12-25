#include "CSharpHost.hpp"
#include "CSharpResourceBridge.hpp"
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
#include <mutex>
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
#include "engine/ManagedSceneRuntime.hpp"
#include "input/KeyboardController.hpp"
#include "input/InputSystem.hpp"
#include "physics/CharacterController.hpp"
#include "physics/PhysicsWorld.hpp"
#include "world/Scene.hpp"
#include "world/SceneAsset.hpp"
#include "world/SceneAssetLoader.hpp"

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

        struct NativeRaycastHitRecord {
            uint64_t handle = 0;
            Vec3 point{};
            Vec3 normal{};
            float distance = 0.f;
            uint32_t bodyId = 0;
        };
        static_assert(sizeof(NativeRaycastHitRecord) == 40);

        struct NativeSceneObjectRecord {
            uint32_t localId = 0;
            uint32_t parentLocalId = 0;
            uint64_t handle = 0;
            std::vector<core::SceneComponentDesc> components;
        };

        struct NativeSceneInstanceRecord {
            std::vector<NativeSceneObjectRecord> objects;
        };

        std::unordered_map<uint64_t, NativeSceneInstanceRecord>& nativeSceneInstances() {
            static auto* instances = new std::unordered_map<uint64_t, NativeSceneInstanceRecord>();
            return *instances;
        }

        std::atomic<uint64_t> g_nextSceneInstanceToken{1};
        std::string g_lastSceneInstanceError;

        struct CharacterControllerStore {
            std::mutex mutex;
            std::unordered_map<uint64_t, std::unique_ptr<physics::CharacterController>> controllers;
            uint64_t next = 1;
        };

        CharacterControllerStore& characterControllers() {
            static auto* store = new CharacterControllerStore();
            return *store;
        }

        constexpr int MaxPrefabDepth = 16;

        struct PrefabPlacement {
            core::math::Vector3 position{};
            core::math::Quaternion rotation = core::math::Quaternion::identity();
        };

        PrefabPlacement composePlacement(const PrefabPlacement& base, const PrefabPlacement& local) {
            PrefabPlacement result;
            result.position = base.position + base.rotation.rotate(local.position);
            result.rotation = base.rotation * local.rotation;
            return result;
        }

        std::string prefabCycleKey(const std::string& uri, const core::SceneAsset& asset) {
            if (asset.resolvedSource.valid()) return asset.resolvedSource.cacheKey();
            return "uri:" + uri;
        }

        void applyPrefabOverrides(core::SceneAssetEntity& entity,
                                  const std::vector<core::SceneProperty>& overrides) {
            if (overrides.empty()) return;
            for (auto& component : entity.components) {
                for (auto& property : component.properties) {
                    for (const auto& overrideProperty : overrides) {
                        if (property.name != overrideProperty.name) continue;
                        property.value = overrideProperty.value;
                    }
                }
            }
        }

        bool expandNestedPrefabs(
                core::SceneAsset& asset,
                const core::Scene&,
                const core::package::ResourceIdentity&,
                std::unordered_set<std::string>& activePrefabs,
                std::unordered_map<std::string, core::SceneAsset>& prefabCache,
                int depth,
                uint32_t& nextLocalId,
                std::string& error);

        bool expandPrefabReference(
                const std::string& uri,
                const PrefabPlacement& placement,
                const core::package::ResourceIdentity& parentSource,
                uint32_t parentLocalId,
                const std::vector<core::SceneProperty>& overrides,
                std::unordered_set<std::string>& activePrefabs,
                std::unordered_map<std::string, core::SceneAsset>& prefabCache,
                int depth,
                uint32_t& nextLocalId,
                std::vector<core::SceneAssetEntity>& output,
                std::string& error) {
            if (depth > MaxPrefabDepth) {
                error = "Prefab nesting exceeds maxDepth " + std::to_string(MaxPrefabDepth) +
                        " while expanding '" + uri + "'.";
                return false;
            }
            const core::package::ResourceResolveContext resolveContext =
                parentSource.valid() ? core::package::ResourceResolveContext::from(parentSource)
                                     : core::package::ResourceResolveContext{};
            std::string cacheKey = (parentSource.valid() ? parentSource.mountId + "|" : "") + uri;
            auto found = prefabCache.find(cacheKey);
            if (found == prefabCache.end()) {
                auto resolved = CSharpResourceBridge::instance().resolveSceneAsset(uri, resolveContext);
                if (!resolved) {
                    error = "Could not resolve nested prefab '" + uri + "'.";
                    return false;
                }
                found = prefabCache.emplace(cacheKey, std::move(*resolved)).first;
            }
            const core::SceneAsset& prefab = found->second;
            const std::string cycleKey = prefabCycleKey(uri, prefab);
            if (activePrefabs.contains(cycleKey)) {
                error = "Prefab cycle detected while expanding '" + uri + "'.";
                return false;
            }
            activePrefabs.insert(cycleKey);
            struct ActiveGuard {
                std::unordered_set<std::string>& active;
                std::string key;
                ~ActiveGuard() { active.erase(key); }
            } guard{activePrefabs, cycleKey};

            std::unordered_map<uint32_t, uint32_t> remapped;
            for (const auto& entity : prefab.entities) {
                if (entity.localId == 0) continue;
                if (!entity.prefabUri.empty()) {
                    // Nested prefab placeholders are replaced by the expanded prefab. Its
                    // localId is reserved for the parent lookup and is not itself emitted.
                    remapped[entity.localId] = parentLocalId;
                } else {
                    remapped[entity.localId] = nextLocalId++;
                }
            }

            for (const auto& sourceEntity : prefab.entities) {
                PrefabPlacement localPlacement;
                localPlacement.position = sourceEntity.position;
                localPlacement.rotation = sourceEntity.rotation;
                const PrefabPlacement placed = composePlacement(placement, localPlacement);

                uint32_t mappedParent = 0;
                if (sourceEntity.parentLocalId == 0) {
                    mappedParent = parentLocalId;
                } else if (const auto it = remapped.find(sourceEntity.parentLocalId);
                           it != remapped.end()) {
                    mappedParent = it->second;
                }

                if (!sourceEntity.prefabUri.empty()) {
                    // Outer overrides are applied last so a prefab variant can override a
                    // property declared by a prefab nested inside it.
                    std::vector<core::SceneProperty> combinedOverrides =
                        sourceEntity.prefabOverrides;
                    combinedOverrides.insert(combinedOverrides.end(), overrides.begin(),
                                             overrides.end());
                    if (!expandPrefabReference(sourceEntity.prefabUri, placed,
                                               prefab.resolvedSource.valid()
                                                   ? prefab.resolvedSource : parentSource,
                                               mappedParent, combinedOverrides,
                                               activePrefabs, prefabCache, depth + 1,
                                               nextLocalId, output, error))
                        return false;
                    continue;
                }

                core::SceneAssetEntity entity = sourceEntity;
                entity.localId = remapped[sourceEntity.localId];
                entity.parentLocalId = mappedParent;
                entity.position = placed.position;
                entity.rotation = placed.rotation;
                // Keep entity root metadata coherent for legacy entities that also use it.
                entity.root.position = placed.position;
                entity.root.rotation = placed.rotation;
                applyPrefabOverrides(entity, overrides);
                output.push_back(std::move(entity));
            }
            return true;
        }

        bool expandNestedPrefabs(
                core::SceneAsset& asset,
                const core::Scene& world,
                const core::package::ResourceIdentity& source,
                std::unordered_set<std::string>& activePrefabs,
                std::unordered_map<std::string, core::SceneAsset>& prefabCache,
                int depth,
                uint32_t& nextLocalId,
                std::string& error) {
            if (depth > MaxPrefabDepth) {
                error = "Prefab nesting exceeds maxDepth " + std::to_string(MaxPrefabDepth) + ".";
                return false;
            }
            bool seeded = false;
            if (asset.kind == core::SceneAssetKind::Prefab) {
                const std::string key = prefabCycleKey(asset.sourcePath, asset);
                if (activePrefabs.contains(key)) {
                    error = "Prefab cycle detected while expanding '" + asset.sourcePath + "'.";
                    return false;
                }
                activePrefabs.insert(key);
                seeded = true;
            }
            struct SeedGuard {
                std::unordered_set<std::string>& active;
                std::string key;
                bool& seeded;
                ~SeedGuard() {
                    if (seeded) active.erase(key);
                }
            } guard{activePrefabs,
                    asset.kind == core::SceneAssetKind::Prefab
                        ? prefabCycleKey(asset.sourcePath, asset) : std::string{},
                    seeded};

            std::vector<core::SceneAssetEntity> expanded;
            expanded.reserve(asset.entities.size());
            for (const auto& entity : asset.entities) {
                if (entity.prefabUri.empty()) {
                    expanded.push_back(entity);
                    continue;
                }
                PrefabPlacement placement;
                placement.position = entity.position;
                placement.rotation = entity.rotation;
                const auto context = asset.resolvedSource.valid() ? asset.resolvedSource : source;
                if (!expandPrefabReference(entity.prefabUri, placement, context,
                                           entity.parentLocalId, entity.prefabOverrides,
                                           activePrefabs, prefabCache, depth + 1,
                                           nextLocalId, expanded, error))
                    return false;
            }
            asset.entities = std::move(expanded);
            return true;
        }

        const core::SceneProperty* findNativeSceneProperty(uint64_t token, int32_t objectIndex,
                                                           int32_t componentIndex,
                                                           int32_t propertyIndex) {
            const auto it = nativeSceneInstances().find(token);
            if (it == nativeSceneInstances().end() || objectIndex < 0 ||
                static_cast<size_t>(objectIndex) >= it->second.objects.size()) return nullptr;
            const auto& components =
                it->second.objects[static_cast<size_t>(objectIndex)].components;
            if (componentIndex < 0 || static_cast<size_t>(componentIndex) >= components.size())
                return nullptr;
            const auto& properties = components[static_cast<size_t>(componentIndex)].properties;
            if (propertyIndex < 0 || static_cast<size_t>(propertyIndex) >= properties.size())
                return nullptr;
            return &properties[static_cast<size_t>(propertyIndex)];
        }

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
        // CoreCLR, with an independent, collectible assembly context per mode. Petrol.Api
        // itself lives in the process-wide shared context so mounts/modes see one API identity.
        struct ModeContext {
            explicit ModeContext(Coral::HostInstance& host)
                : host(host), name(nextName()), context(host.CreateAssemblyLoadContext(name)) {}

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
            std::string name;
            Coral::AssemblyLoadContext context;
            Coral::ManagedObject bridge;
        };
    }

    struct CSharpHost::State {
        explicit State(std::filesystem::path directory)
            : runtimeDirectory(std::filesystem::absolute(std::move(directory)).lexically_normal()) {}

        template<class Callback>
        static auto nativeCall(Callback callback) noexcept -> std::invoke_result_t<Callback, State&> {
            using Result = std::invoke_result_t<Callback, State&>;
            // Engine-driven scene ticks call managed code outside a mode/overlay lifecycle
            // hook, so fall back to a stateless host state for handle-only operations.
            static State fallback(std::filesystem::path{});
            try {
                return callback(active ? *active : fallback);
            } catch (const std::exception& error) {
                std::cerr << "[C#] " << error.what() << '\n';
            } catch (...) {
                std::cerr << "[C#] Native call failed\n";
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

        struct ExposedUnits {
            std::unordered_map<uint64_t, std::weak_ptr<GameObject>> units;
            // Canonical handle per live unit id within the current session. Reusing it keeps
            // SceneInstance component ownership and physics body -> GameObject callbacks on the
            // same wrapper even when a managed call runs through the stateless fallback host.
            std::unordered_map<uint32_t, uint64_t> handleByUnitId;
        };

        static ExposedUnits& exposedUnits() {
            // Immortal storage: handles stay process-wide because Petrol.Api itself is shared
            // between the mode host and C# mounts.
            static auto* exposed = new ExposedUnits();
            return *exposed;
        }

        std::shared_ptr<GameObject> resolve(uint64_t handle) {
            auto& registry = exposedUnits().units;
            auto found = registry.find(handle);
            if (found == registry.end()) return {};
            auto unit = found->second.lock();
            if (unit && !unit->isDead()) return unit;
            registry.erase(found);
            return {};
        }

        static uint32_t nextGeneration() {
            static std::atomic<uint32_t> next{1};
            return next++;
        }

        uint64_t expose(const std::shared_ptr<GameObject>& unit) {
            if (!unit) return 0;
            auto& registry = exposedUnits();
            const uint32_t unitId = static_cast<uint32_t>(unit->id());
            if (const auto existing = registry.handleByUnitId.find(unitId);
                existing != registry.handleByUnitId.end()) {
                if (const auto found = registry.units.find(existing->second);
                    found != registry.units.end()) {
                    if (const auto live = found->second.lock();
                        live && !live->isDead() && live.get() == unit.get()) {
                        exposedHandles.insert(existing->second);
                        return existing->second;
                    }
                }
                registry.handleByUnitId.erase(existing);
            }
            // The engine ID identifies the object. A fresh generation after reset
            // or reload prevents stale wrappers from resolving in a later session.
            const auto handle = (uint64_t{generation} << 32) | unitId;
            registry.units[handle] = unit;
            registry.handleByUnitId[unitId] = handle;
            exposedHandles.insert(handle);
            return handle;
        }

        void releaseHandle(uint64_t handle) {
            auto& registry = exposedUnits();
            if (const auto it = registry.units.find(handle); it != registry.units.end()) {
                const auto live = it->second.lock();
                if (live) {
                    const uint32_t unitId = static_cast<uint32_t>(live->id());
                    if (const auto rev = registry.handleByUnitId.find(unitId);
                        rev != registry.handleByUnitId.end() && rev->second == handle)
                        registry.handleByUnitId.erase(rev);
                }
                registry.units.erase(it);
            }
        }

        void resetHandles() {
            for (uint64_t handle : exposedHandles) releaseHandle(handle);
            exposedHandles.clear();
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
                std::cout << "[C#] " << text(bytes, size) << '\n';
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
            add("RaycastAllNative", [](Vec3 origin, Vec3 direction, float maxDistance,
                                       NativeRaycastHitRecord* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    auto& phys = physics::PhysicsWorld::instance();
                    if (!phys.ready() || !(maxDistance > 0.f) || !std::isfinite(maxDistance))
                        return 0;
                    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) ||
                        !std::isfinite(origin.z) || !std::isfinite(direction.x) ||
                        !std::isfinite(direction.y) || !std::isfinite(direction.z))
                        return 0;
                    const float length = std::sqrt(direction.x * direction.x +
                                                   direction.y * direction.y +
                                                   direction.z * direction.z);
                    if (!(length > 1e-6f)) return 0;
                    const core::math::Vector3 dir{direction.x / length,
                                                  direction.y / length,
                                                  direction.z / length};
                    const core::math::Vector3 from{origin.x, origin.y, origin.z};
                    const core::math::Vector3 to = from + dir * maxDistance;
                    const auto hits = phys.raycastAll(from, to);
                    std::vector<NativeRaycastHitRecord> records;
                    records.reserve(hits.size());
                    std::unordered_set<uint32_t> seenBodies;
                    for (const auto& hit : hits) {
                        if (!hit.hit || hit.body == physics::INVALID_BODY) continue;
                        if (!seenBodies.insert(hit.body).second) continue;
                        uint64_t gameObjectHandle = 0;
                        GameObject* owner = core::Scene::instance()
                            ? core::Scene::instance()->findGameObjectByBody(hit.body)
                            : GameObject::byBody(hit.body);
                        if (owner && !owner->isDead() && GameObject::isLive(owner)) {
                            try {
                                gameObjectHandle = state.expose(owner->shared_from_this());
                            } catch (...) {
                                gameObjectHandle = 0;
                            }
                        }
                        NativeRaycastHitRecord record;
                        record.handle = gameObjectHandle;
                        record.point = {hit.point.x, hit.point.y, hit.point.z};
                        record.normal = {hit.normal.x, hit.normal.y, hit.normal.z};
                        record.distance = hit.fraction * maxDistance;
                        record.bodyId = hit.body;
                        records.push_back(record);
                    }
                    if (output && capacity > 0) {
                        const size_t count = std::min(records.size(), static_cast<size_t>(capacity));
                        std::copy_n(records.begin(), count, output);
                    }
                    return static_cast<int32_t>(records.size());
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
                    state.releaseHandle(handle);
                    state.exposedHandles.erase(handle);
                });
            });
            add("GetAllHandlesNative", [](uint64_t* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    const auto* world = core::Scene::instance();
                    if (!world) return 0;
                    if (!output) {
                        for (auto it = state.exposedHandles.begin(); it != state.exposedHandles.end();) {
                            const auto unit = state.resolve(*it);
                            if (!unit) it = state.exposedHandles.erase(it);
                            else ++it;
                        }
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
            add("RaycastNative", [](Vec3 origin, Vec3 direction, float maxDistance,
                                    uint64_t* outHandle, Vec3* outPoint, Vec3* outNormal,
                                    float* outDistance, uint32_t* outBodyId) {
                return nativeCall([&](State& state) -> int32_t {
                    auto& phys = physics::PhysicsWorld::instance();
                    if (!phys.ready() || !(maxDistance > 0.f) || !std::isfinite(maxDistance))
                        return 0;
                    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) ||
                        !std::isfinite(origin.z) || !std::isfinite(direction.x) ||
                        !std::isfinite(direction.y) || !std::isfinite(direction.z))
                        return 0;
                    const float length = std::sqrt(direction.x * direction.x +
                                                   direction.y * direction.y +
                                                   direction.z * direction.z);
                    if (!(length > 1e-6f)) return 0;
                    const core::math::Vector3 dir{direction.x / length,
                                                  direction.y / length,
                                                  direction.z / length};
                    const core::math::Vector3 from{origin.x, origin.y, origin.z};
                    const core::math::Vector3 to = from + dir * maxDistance;
                    const auto hit = phys.raycast(from, to);
                    if (!hit.hit) return 0;
                    uint64_t gameObjectHandle = 0;
                    GameObject* owner = GameObject::byBody(hit.body);
                    if (owner && core::Scene::instance())
                        owner = core::Scene::instance()->findGameObjectByBody(hit.body);
                    if (owner && !owner->isDead() && GameObject::isLive(owner)) {
                        try {
                            gameObjectHandle = state.expose(owner->shared_from_this());
                        } catch (...) {
                            gameObjectHandle = 0;
                        }
                    }
                    if (outHandle) *outHandle = gameObjectHandle;
                    if (outPoint) *outPoint = {hit.point.x, hit.point.y, hit.point.z};
                    if (outNormal) *outNormal = {hit.normal.x, hit.normal.y, hit.normal.z};
                    if (outDistance) *outDistance = hit.fraction * maxDistance;
                    if (outBodyId) *outBodyId = hit.body;
                    return 1;
                });
            });
            add("OverlapBoxNative", [](Vec3 center, Vec3 halfExtents, const Quat* rotation,
                                       uint64_t* output, int32_t capacity) {
                return nativeCall([&](State& state) -> int32_t {
                    auto& phys = physics::PhysicsWorld::instance();
                    if (!phys.ready()) return 0;
                    const core::math::Quaternion rot = rotation
                        ? core::math::Quaternion(rotation->x, rotation->y, rotation->z, rotation->w)
                        : core::math::Quaternion::identity();
                    const auto bodies = phys.overlapBox(
                        {center.x, center.y, center.z},
                        {halfExtents.x, halfExtents.y, halfExtents.z}, rot);
                    std::vector<uint64_t> handles;
                    handles.reserve(bodies.size());
                    std::unordered_set<uint32_t> seen;
                    for (const auto bodyId : bodies) {
                        GameObject* owner = core::Scene::instance()
                            ? core::Scene::instance()->findGameObjectByBody(bodyId)
                            : GameObject::byBody(bodyId);
                        if (!owner || owner->isDead() || !GameObject::isLive(owner))
                            continue;
                        if (!seen.insert(static_cast<uint32_t>(owner->id())).second)
                            continue;
                        try {
                            const auto handle = state.expose(owner->shared_from_this());
                            if (handle != 0) handles.push_back(handle);
                        } catch (...) {
                        }
                    }
                    return copyToBuffer(std::span<const uint64_t>(handles), output, capacity);
                });
            });
            add("CreateCharacterControllerNative", [](Vec3 position, float radius, float height) -> uint64_t {
                return nativeCall([&](State&) -> uint64_t {
                    if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
                        !std::isfinite(position.z))
                        return 0;
                    physics::CharacterControllerOptions options;
                    if (std::isfinite(radius) && radius > 0.f) options.radius = radius;
                    if (std::isfinite(height) && height > 0.f) options.height = height;
                    auto controller = std::make_unique<physics::CharacterController>(options);
                    controller->setPosition({position.x, position.y, position.z});
                    auto& store = characterControllers();
                    std::lock_guard lock(store.mutex);
                    const uint64_t handle = store.next++;
                    store.controllers.emplace(handle, std::move(controller));
                    return handle;
                });
            });
            add("DestroyCharacterControllerNative", [](uint64_t handle) {
                if (handle == 0) return;
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                store.controllers.erase(handle);
            });
            add("CharacterControllerSetPositionNative", [](uint64_t handle, Vec3 position) {
                if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
                    !std::isfinite(position.z))
                    return;
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end())
                    it->second->setPosition({position.x, position.y, position.z});
            });
            add("CharacterControllerGetPositionNative", [](uint64_t handle) -> Vec3 {
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end()) {
                    const auto p = it->second->position();
                    return {p.x, p.y, p.z};
                }
                return {};
            });
            add("CharacterControllerSetVelocityNative", [](uint64_t handle, Vec3 velocity) {
                if (!std::isfinite(velocity.x) || !std::isfinite(velocity.y) ||
                    !std::isfinite(velocity.z))
                    return;
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end())
                    it->second->setVelocity({velocity.x, velocity.y, velocity.z});
            });
            add("CharacterControllerGetVelocityNative", [](uint64_t handle) -> Vec3 {
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end()) {
                    const auto v = it->second->velocity();
                    return {v.x, v.y, v.z};
                }
                return {};
            });
            add("CharacterControllerIsOnGroundNative", [](uint64_t handle) -> int32_t {
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end())
                    return it->second->grounded() ? 1 : 0;
                return 0;
            });
            add("CharacterControllerGetGroundNormalNative", [](uint64_t handle) -> Vec3 {
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end()) {
                    const auto n = it->second->groundNormal();
                    return {n.x, n.y, n.z};
                }
                return {0.f, 0.f, 1.f};
            });
            add("CharacterControllerMoveNative", [](uint64_t handle, float dt) {
                if (!(dt > 0.f) || !std::isfinite(dt)) return;
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                const auto it = store.controllers.find(handle);
                if (it == store.controllers.end()) return;
                auto& controller = *it->second;
                auto& phys = physics::PhysicsWorld::instance();
                const auto gravity = phys.ready() ? phys.gravity()
                                                   : core::math::Vector3{0.f, 0.f, -981.f};
                controller.step(dt, controller.velocity(), gravity);
            });
            add("CharacterControllerSetSizeNative", [](uint64_t handle, float radius, float height) -> int32_t {
                if (!(radius > 0.f) || !(height > 0.f) ||
                    !std::isfinite(radius) || !std::isfinite(height))
                    return 0;
                auto& store = characterControllers();
                std::lock_guard lock(store.mutex);
                if (const auto it = store.controllers.find(handle); it != store.controllers.end())
                    return it->second->setSize(radius, height) ? 1 : 0;
                return 0;
            });
            add("ResolveBodyHandleNative", [](uint32_t bodyId) -> uint64_t {
                return nativeCall([&](State& state) -> uint64_t {
                    GameObject* owner = core::Scene::instance()
                        ? core::Scene::instance()->findGameObjectByBody(bodyId)
                        : GameObject::byBody(bodyId);
                    if (!owner || owner->isDead() || !GameObject::isLive(owner))
                        return 0;
                    try {
                        return state.expose(owner->shared_from_this());
                    } catch (...) {
                        return 0;
                    }
                });
            });
            add("MoveKinematicNative", [](uint64_t handle, Vec3 targetPosition,
                                          const Quat* targetRotation, float dt) {
                nativeCall([&](State& state) {
                    auto unit = state.resolve(handle);
                    if (!unit) return;
                    if (!std::isfinite(targetPosition.x) || !std::isfinite(targetPosition.y) ||
                        !std::isfinite(targetPosition.z) || !targetRotation)
                        return;
                    if (!std::isfinite(targetRotation->x) || !std::isfinite(targetRotation->y) ||
                        !std::isfinite(targetRotation->z) || !std::isfinite(targetRotation->w))
                        return;
                    const core::math::Vector3 position{targetPosition.x, targetPosition.y,
                                                       targetPosition.z};
                    const core::math::Quaternion rotation{targetRotation->x, targetRotation->y,
                                                          targetRotation->z, targetRotation->w};
                    unit->moveKinematicTransform(position, rotation, dt);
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
                    if (const auto unit = state.resolve(handle)) {
                        unit->setWorldPosition({pos.x, pos.y, pos.z});
                        unit->markExternalTeleport();
                    }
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
                    if (rotation && std::isfinite(rotation->x) && std::isfinite(rotation->y) &&
                        std::isfinite(rotation->z) && std::isfinite(rotation->w)) {
                        if (const auto unit = state.resolve(handle))
                            unit->setWorldRotation({rotation->x, rotation->y, rotation->z,
                                                    rotation->w});
                    }
                });
            });
            add("GetParentNative", [](uint64_t handle) -> uint64_t {
                return nativeCall([&](State& state) -> uint64_t {
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    GameObject* parent = unit->hierarchyParent();
                    if (!parent || parent->isDead() || !GameObject::isLive(parent)) return 0;
                    try { return state.expose(parent->shared_from_this()); }
                    catch (...) { return 0; }
                });
            });
            add("SetParentNative", [](uint64_t handle, uint64_t parentHandle) -> int32_t {
                return nativeCall([&](State& state) -> int32_t {
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    if (parentHandle == 0)
                        return unit->setHierarchyParent(nullptr) ? 1 : 0;
                    const auto parent = state.resolve(parentHandle);
                    if (!parent) return 0;
                    return unit->setHierarchyParent(parent.get()) ? 1 : 0;
                });
            });
            add("GetChildCountNative", [](uint64_t handle) -> int32_t {
                return nativeCall([&](State& state) -> int32_t {
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    int32_t count = 0;
                    for (GameObject* child : unit->hierarchyChildren())
                        if (child && !child->isDead() && GameObject::isLive(child)) ++count;
                    return count;
                });
            });
            add("GetChildHandleNative", [](uint64_t handle, int32_t index) -> uint64_t {
                return nativeCall([&](State& state) -> uint64_t {
                    if (index < 0) return 0;
                    const auto unit = state.resolve(handle);
                    if (!unit) return 0;
                    int32_t current = 0;
                    for (GameObject* child : unit->hierarchyChildren()) {
                        if (!child || child->isDead() || !GameObject::isLive(child)) continue;
                        if (current++ != index) continue;
                        try { return state.expose(child->shared_from_this()); }
                        catch (...) { return 0; }
                    }
                    return 0;
                });
            });
            add("GetLocalPositionNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> Vec3 {
                    if (const auto unit = state.resolve(handle)) {
                        const auto pos = unit->hierarchyLocalPosition();
                        return {pos.x, pos.y, pos.z};
                    }
                    return {};
                });
            });
            add("SetLocalPositionNative", [](uint64_t handle, Vec3 pos) {
                nativeCall([&](State& state) {
                    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
                        return;
                    if (const auto unit = state.resolve(handle))
                        unit->setHierarchyLocalPosition({pos.x, pos.y, pos.z});
                });
            });
            add("GetLocalRotationNative", [](uint64_t handle, Quat* output) {
                nativeCall([&](State& state) {
                    if (!output) return;
                    if (const auto unit = state.resolve(handle)) {
                        const auto rot = unit->hierarchyLocalRotation();
                        *output = {rot.x, rot.y, rot.z, rot.w};
                    }
                });
            });
            add("SetLocalRotationNative", [](uint64_t handle, const Quat* rotation) {
                nativeCall([&](State& state) {
                    if (!rotation || !std::isfinite(rotation->x) || !std::isfinite(rotation->y) ||
                        !std::isfinite(rotation->z) || !std::isfinite(rotation->w))
                        return;
                    if (const auto unit = state.resolve(handle))
                        unit->setHierarchyLocalRotation(
                            {rotation->x, rotation->y, rotation->z, rotation->w});
                });
            });
            add("GetScaleNative", [](uint64_t handle) {
                return nativeCall([&](State& state) -> Vec3 {
                    if (const auto unit = state.resolve(handle)) {
                        const auto scale = unit->getUnitScale();
                        return {scale.x, scale.y, scale.z};
                    }
                    return {1.f, 1.f, 1.f};
                });
            });
            add("SetScaleNative", [](uint64_t handle, Vec3 scale) {
                nativeCall([&](State& state) {
                    if (!std::isfinite(scale.x) || !std::isfinite(scale.y) || !std::isfinite(scale.z))
                        return;
                    if (const auto unit = state.resolve(handle))
                        unit->setUnitScale({scale.x, scale.y, scale.z});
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
            add("GetCameraRotationNative", [](Quat* output) {
                nativeCall([&](State&) {
                    if (!output) return;
                    if (const auto* camera = activeCamera()) {
                        const auto rot = camera->rotation();
                        *output = {rot.x, rot.y, rot.z, rot.w};
                    } else {
                        *output = {0.f, 0.f, 0.f, 1.f};
                    }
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
            add("OpenSceneInstanceNative", [](const char* bytes, int32_t size) {
                return nativeCall([&](State& state) -> uint64_t {
                    g_lastSceneInstanceError.clear();
                    auto* world = core::Scene::instance();
                    const auto path = std::string(text(bytes, size));
                    if (!world || path.empty()) return 0;
                    auto asset = world->resolveSceneAsset(path, false);
                    if (!asset) return 0;
                    // Expand nested prefab references before applying the asset. Each prefab
                    // occurrence gets fresh LocalIds; cycle/depth checks produce a controlled
                    // error instead of recursing until the stack overflows.
                    std::unordered_map<std::string, core::SceneAsset> prefabCache;
                    std::unordered_set<std::string> activePrefabs;
                    std::string expansionError;
                    uint32_t nextLocalId = 1;
                    for (const auto& entity : asset->entities)
                        nextLocalId = std::max(nextLocalId, entity.localId + 1);
                    if (!expandNestedPrefabs(*asset, *world, asset->resolvedSource,
                                             activePrefabs, prefabCache, 0, nextLocalId,
                                             expansionError)) {
                        g_lastSceneInstanceError = expansionError.empty()
                            ? "Could not expand prefab asset." : expansionError;
                        return 0;
                    }
                    std::unordered_map<uint32_t, GameObject*> byLocalId;
                    const auto objects = world->applySceneAsset(
                        *asset, asset->kind != core::SceneAssetKind::Unit, &byLocalId);
                    NativeSceneInstanceRecord record;
                    record.objects.reserve(objects.size());
                    for (size_t i = 0; i < objects.size(); ++i) {
                        auto* unit = objects[i];
                        if (!unit || unit->isDead()) continue;
                        NativeSceneObjectRecord object;
                        if (i < asset->entities.size()) {
                            object.localId = asset->entities[i].localId;
                            object.parentLocalId = asset->entities[i].parentLocalId;
                            object.components = asset->entities[i].components;
                        }
                        object.handle = state.expose(unit->shared_from_this());
                        record.objects.push_back(std::move(object));
                    }
                    const uint64_t token = g_nextSceneInstanceToken.fetch_add(1);
                    nativeSceneInstances().emplace(token, std::move(record));
                    return token;
                });
            });
            add("GetLastSceneInstanceErrorNative", [](char* output, int32_t capacity) {
                return copyToBuffer(std::span<const char>(g_lastSceneInstanceError.data(),
                                                         g_lastSceneInstanceError.size()),
                                    output, capacity);
            });
            add("ReleaseSceneInstanceNative", [](uint64_t token) {
                nativeCall([&](State&) { nativeSceneInstances().erase(token); });
            });
            add("GetSceneInstanceObjectCountNative", [](uint64_t token) {
                const auto it = nativeSceneInstances().find(token);
                return it == nativeSceneInstances().end()
                    ? 0 : static_cast<int32_t>(it->second.objects.size());
            });
            add("GetSceneInstanceObjectHandleNative", [](uint64_t token, int32_t index) -> uint64_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || index < 0 ||
                    static_cast<size_t>(index) >= it->second.objects.size()) return 0;
                return it->second.objects[static_cast<size_t>(index)].handle;
            });
            add("GetSceneInstanceObjectLocalIdNative", [](uint64_t token, int32_t index) -> uint32_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || index < 0 ||
                    static_cast<size_t>(index) >= it->second.objects.size()) return 0;
                return it->second.objects[static_cast<size_t>(index)].localId;
            });
            add("GetSceneInstanceObjectParentLocalIdNative",
                [](uint64_t token, int32_t index) -> uint32_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || index < 0 ||
                    static_cast<size_t>(index) >= it->second.objects.size()) return 0;
                return it->second.objects[static_cast<size_t>(index)].parentLocalId;
            });
            add("GetSceneInstanceObjectComponentCountNative", [](uint64_t token, int32_t index) -> int32_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || index < 0 ||
                    static_cast<size_t>(index) >= it->second.objects.size()) return 0;
                return static_cast<int32_t>(
                    it->second.objects[static_cast<size_t>(index)].components.size());
            });
            add("GetSceneInstanceComponentTypeNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   char* output, int32_t capacity) -> int32_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || objectIndex < 0 ||
                    static_cast<size_t>(objectIndex) >= it->second.objects.size()) return -1;
                const auto& components =
                    it->second.objects[static_cast<size_t>(objectIndex)].components;
                if (componentIndex < 0 || static_cast<size_t>(componentIndex) >= components.size())
                    return -1;
                const auto& type = components[static_cast<size_t>(componentIndex)].type;
                return copyToBuffer(std::span<const char>(type.data(), type.size()), output, capacity);
            });
            add("GetSceneInstanceComponentPropertyCountNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex) -> int32_t {
                const auto it = nativeSceneInstances().find(token);
                if (it == nativeSceneInstances().end() || objectIndex < 0 ||
                    static_cast<size_t>(objectIndex) >= it->second.objects.size()) return 0;
                const auto& components =
                    it->second.objects[static_cast<size_t>(objectIndex)].components;
                if (componentIndex < 0 || static_cast<size_t>(componentIndex) >= components.size())
                    return 0;
                return static_cast<int32_t>(
                    components[static_cast<size_t>(componentIndex)].properties.size());
            });
            add("GetSceneInstancePropertyNameNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex, char* output, int32_t capacity) -> int32_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                if (!property) return -1;
                return copyToBuffer(std::span<const char>(property->name.data(), property->name.size()),
                                    output, capacity);
            });
            add("GetSceneInstancePropertyKindNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> int32_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                return property ? static_cast<int32_t>(property->value.index()) : -1;
            });
            add("GetSceneInstancePropertyBoolNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> int32_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<bool>(&property->value) : nullptr;
                return value && *value ? 1 : 0;
            });
            add("GetSceneInstancePropertyInt64Native",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> int64_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<int64_t>(&property->value) : nullptr;
                return value ? *value : 0;
            });
            add("GetSceneInstancePropertyFloatNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> float {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<float>(&property->value) : nullptr;
                return value ? *value : 0.f;
            });
            add("GetSceneInstancePropertyStringNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex, char* output, int32_t capacity) -> int32_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<std::string>(&property->value) : nullptr;
                if (!value) return -1;
                return copyToBuffer(std::span<const char>(value->data(), value->size()),
                                    output, capacity);
            });
            add("GetSceneInstancePropertyVec3Native",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> Vec3 {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<core::math::Vector3>(&property->value)
                                             : nullptr;
                return value ? Vec3{value->x, value->y, value->z} : Vec3{};
            });
            add("GetSceneInstancePropertyEntityNative",
                [](uint64_t token, int32_t objectIndex, int32_t componentIndex,
                   int32_t propertyIndex) -> uint32_t {
                const auto* property =
                    findNativeSceneProperty(token, objectIndex, componentIndex, propertyIndex);
                const auto* value = property ? std::get_if<core::SceneEntityRef>(&property->value)
                                             : nullptr;
                return value ? value->localId : 0;
            });
            api.UploadInternalCalls();
        }

        std::unique_ptr<ModeContext> load() {
            auto loaded = std::make_unique<ModeContext>(runtime->host);
            if (loaded->context.GetContextId() == -1) throw std::runtime_error("Could not create a Coral load context");
            if (!sharedApi) sharedApi = acquireSharedPetrolApi(runtimeDirectory);
            auto& api = *sharedApi->assembly;
            bind(api);
            loaded->bridge = sharedApi->modeHostType->CreateInstance();
            if (!loaded->bridge.IsValid())
                throw std::runtime_error("Could not create a Petrol.ModeHost instance");
            Coral::ScopedString path = Coral::String::New(utf8Path(assembly));
            Coral::ScopedString contextName = Coral::String::New(loaded->name);
            if (loaded->bridge.InvokeMethod<int32_t>("Initialize",
                    static_cast<Coral::String>(path),
                    static_cast<Coral::String>(contextName)) != 1)
                throw std::runtime_error("Could not initialize C# mode " + utf8Path(assembly));
            return loaded;
        }

        template<class... Args>
        void invoke(std::string_view hook, Args... args) {
            if (!mode) return;
            struct ActiveScope {
                State* previous;
                ~ActiveScope() { active = previous; }
            } scope{std::exchange(active, this)};
            mode->bridge.InvokeMethod(hook, std::move(args)...);
        }

        void unloadMode() {
            invoke("OnShutdown");
            closeUiDocuments();
            if (auto* system = input::InputSystem::instance())
                system->setWantMouseCapture(false);
            resetHandles();
            reloadRequested = false;
            if (mode) mode->bridge.Destroy();
            mode.reset();
        }

        std::filesystem::path effectiveStorageRoot() const {
            if (!storageRoot.empty()) return storageRoot;
            const std::string stem = assembly.empty() ? "default" : sanitizeStorageId(assembly.stem().string());
            return runtimeDirectory / "user_data" / stem;
        }

        static std::vector<State*>& hosts() {
            static auto* list = new std::vector<State*>();
            return *list;
        }

        static void registerHost(State* state) {
            auto& list = hosts();
            if (std::find(list.begin(), list.end(), state) == list.end())
                list.push_back(state);
        }

        static void unregisterHost(State* state) {
            auto& list = hosts();
            list.erase(std::remove(list.begin(), list.end(), state), list.end());
        }

        static bool isPrimaryHost(const State* state) {
            const auto& list = hosts();
            return !list.empty() && list.front() == state;
        }

        static thread_local State* active;
        std::filesystem::path runtimeDirectory;
        std::filesystem::path storageRoot;
        std::filesystem::path assembly;
        std::shared_ptr<CoralRuntime> runtime;
        std::shared_ptr<SharedPetrolApi> sharedApi;
        std::unique_ptr<ModeContext> mode;
        std::unordered_set<uint64_t> exposedHandles;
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
        if (!m_state->sharedApi) m_state->sharedApi = acquireSharedPetrolApi(m_state->runtimeDirectory);
        m_state->mode = m_state->load();
        CSharpHost::State::registerHost(m_state.get());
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
        const bool sceneDriver = CSharpHost::State::isPrimaryHost(m_state.get());
        for (int step = 0; step < maxSteps && m_state->fixedAccumulator >= fixedDt; ++step) {
            m_state->invoke("OnFixedUpdate", static_cast<float>(fixedDt));
            if (sceneDriver)
                core::managedSceneRuntime().fixedUpdate(static_cast<float>(fixedDt));
            m_state->fixedAccumulator -= fixedDt;
        }
    }

    void CSharpHost::update(float dt) {
        PETROL_PROFILE_SCOPE("CSharp::update");
        m_state->invoke("OnUpdate", dt);
        if (CSharpHost::State::isPrimaryHost(m_state.get()))
            core::managedSceneRuntime().update(dt);
    }
    void CSharpHost::lateUpdate(float dt) {
        PETROL_PROFILE_SCOPE("CSharp::lateUpdate");
        m_state->invoke("OnLateUpdate", dt);
        if (CSharpHost::State::isPrimaryHost(m_state.get()))
            core::managedSceneRuntime().lateUpdate(dt);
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
        CSharpHost::State::unregisterHost(m_state.get());
        m_state->sharedApi.reset();
        m_state->runtime.reset();
        m_state->fixedAccumulator = 0;
    }
}
