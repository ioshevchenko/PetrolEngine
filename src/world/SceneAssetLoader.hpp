#ifndef PETROLENGINE_SCENEASSETLOADER_HPP
#define PETROLENGINE_SCENEASSETLOADER_HPP

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/Idstring.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"
#include "SceneAsset.hpp"

class GameObject;

namespace core {
    class Scene;

    // Descriptor-based callbacks. Return std::nullopt to decline a request: Scene::spawnUnit
    // then falls back to an empty placeholder object, Scene::spawnAsset returns null, and
    // Scene::load reports the decline without spawning anything.
    using SceneUnitAssetFn =
        std::function<std::optional<SceneAsset>(const Scene&, Idstring, math::Vector3, math::Quaternion)>;
    using SceneLoadAssetFn =
        std::function<std::optional<SceneAsset>(const Scene&, const std::string&, bool)>;
    // Optional availability predicate for neutral Scene::spawnAsset dispatch. When present,
    // a loader only claims ids it reports as available; when absent, the loader is assumed
    // to accept every id.
    using SceneAssetExistsFn = std::function<bool(const Scene&, Idstring)>;
    // Optional generic asset spawn callback. When present, Scene::spawnAsset uses it before
    // falling back to this loader's descriptor loadUnitAsset callback.
    using SceneAssetSpawnFn =
        std::function<GameObject*(const Scene&, Idstring, math::Vector3, math::Quaternion)>;

    // Neutral loader registration record. Runtime modules register one entry under a stable
    // id instead of overwriting process-global hook variables.
    //
    // The descriptor callbacks return a CPU-only SceneAsset that Scene::applySceneAsset applies
    // neutrally; spawnAsset may build runtime objects directly for Scene::spawnAsset.
    struct SceneAssetLoader {
        std::string id;
        // Higher priority loaders win when more than one can satisfy a request; ties keep
        // registration order. Idempotent re-registration with the same id replaces the entry.
        int priority = 0;
        SceneUnitAssetFn loadUnitAsset;
        SceneLoadAssetFn loadSceneAsset;
        SceneAssetExistsFn assetExists;
        SceneAssetSpawnFn spawnAsset;
    };

    class SceneAssetLoaderRegistry {
    public:
        static SceneAssetLoaderRegistry& instance();

        void registerLoader(SceneAssetLoader loader) {
            if (loader.id.empty()) return;
            for (auto& existing : m_loaders) {
                if (existing.id == loader.id) {
                    existing = std::move(loader);
                    return;
                }
            }
            m_loaders.push_back(std::move(loader));
        }

        bool unregisterLoader(std::string_view id) {
            for (auto it = m_loaders.begin(); it != m_loaders.end(); ++it) {
                if (std::string_view(it->id) == id) {
                    m_loaders.erase(it);
                    return true;
                }
            }
            return false;
        }

        void clear() { m_loaders.clear(); }

        [[nodiscard]] const SceneAssetLoader* findLoader(std::string_view id) const {
            for (const auto& loader : m_loaders) {
                if (std::string_view(loader.id) == id) return &loader;
            }
            return nullptr;
        }

        [[nodiscard]] const SceneAssetLoader* findUnitAssetLoader() const {
            return findBest([](const SceneAssetLoader& loader) {
                return static_cast<bool>(loader.loadUnitAsset);
            });
        }

        [[nodiscard]] const SceneAssetLoader* findSceneAssetLoader() const {
            return findBest([](const SceneAssetLoader& loader) {
                return static_cast<bool>(loader.loadSceneAsset);
            });
        }

        // Highest-priority loader that can spawn `id` and does not veto it through its
        // optional availability predicate. Returns null when no loader claims the asset.
        [[nodiscard]] const SceneAssetLoader* findAssetLoader(const Scene& scene, Idstring id) const {
            const SceneAssetLoader* best = nullptr;
            for (const auto& loader : m_loaders) {
                if (!loader.spawnAsset && !loader.loadUnitAsset) continue;
                if (loader.assetExists && !loader.assetExists(scene, id)) continue;
                if (!best || loader.priority > best->priority) best = &loader;
            }
            return best;
        }

        [[nodiscard]] const std::vector<SceneAssetLoader>& loaders() const { return m_loaders; }

    private:
        template <typename Predicate>
        [[nodiscard]] const SceneAssetLoader* findBest(Predicate predicate) const {
            const SceneAssetLoader* best = nullptr;
            for (const auto& loader : m_loaders) {
                if (!predicate(loader)) continue;
                if (!best || loader.priority > best->priority) best = &loader;
            }
            return best;
        }

        std::vector<SceneAssetLoader> m_loaders;
    };

    inline SceneAssetLoaderRegistry& sceneAssetLoaders() {
        return SceneAssetLoaderRegistry::instance();
    }
}

#endif
