#ifndef PETROLENGINE_TEXTURECACHE_HPP
#define PETROLENGINE_TEXTURECACHE_HPP
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

#include "core/AutoCreatedSingleton.hpp"

namespace render::manager {
    // Streaming/refcount layer over TextureManager. TextureManager is the low-level
    // GPU view store (name -> ITextureView, load-once); this tracks script-side retrieve
    // refcounts and services request() loads, so the scripted TextureCache
    // binding stays a thin marshalling shim.
    //
    // Loads are synchronous today: request() loads inline and the binding fires
    // the result callback immediately. The API (priority on request, refcount on
    // retrieve/unretrieve) is shaped so real async streaming can be added later
    // without changing callers — at which point unretrieve would evict at 0.
    class TextureCache : public core::AutoCreatedSingleton<TextureCache> {
        // Decodes a texture path into TextureManager if absent (idempotent).
        // Injected by Scene::init from the renderer so this manager doesn't
        // depend on the concrete renderer type.
        std::function<void(const std::string &)> m_loader;
        // path hash -> outstanding retrieve/request references. Tracked for a
        // future eviction policy and check_textures_loaded; not acted on while
        // the underlying TextureManager is load-once (never evicts).
        std::unordered_map<uint64_t, int> m_refs;

    public:
        void setLoader(std::function<void(const std::string &)> loader);

        // Ensure `path` is decoded into the cache and take a reference.
        void retrieve(const std::string &path);
        // Async-style load: decode now (synchronous) and take a reference; the
        // caller fires the Lua result callback. `priority` is accepted for API
        // parity with the future streaming queue and currently ignored.
        void request(const std::string &path, int priority = 0);
        // Drop a reference taken by retrieve/request. No eviction yet.
        void unretrieve(const std::string &path);

        // True when no streamed load is outstanding. Synchronous loads complete
        // immediately, so nothing is ever pending.
        [[nodiscard]] bool checkLoaded() const { return true; }

        void clear();
    };
}

#endif
