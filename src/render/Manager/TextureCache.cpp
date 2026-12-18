#include "TextureCache.hpp"

#include "core/Math/Hash64.hpp"

namespace render::manager {
    void TextureCache::setLoader(std::function<void(const std::string &)> loader) {
        m_loader = std::move(loader);
    }

    void TextureCache::retrieve(const std::string &path) {
        if (path.empty()) return;
        if (m_loader) m_loader(path);
        ++m_refs[core::math::Hash64::hashString(path, 0)];
    }

    void TextureCache::request(const std::string &path, int /*priority*/) {
        // Synchronous today: identical to retrieve. When streaming lands this
        // enqueues the load and the worker resolves it under `priority`.
        retrieve(path);
    }

    void TextureCache::unretrieve(const std::string &path) {
        if (path.empty()) return;
        const uint64_t h = core::math::Hash64::hashString(path, 0);
        const auto it = m_refs.find(h);
        if (it == m_refs.end()) return;
        if (--it->second <= 0) m_refs.erase(it);
        // No TextureManager eviction yet (load-once); reference reaching 0 only
        // clears bookkeeping. Eviction will hook in here with streaming.
    }

    void TextureCache::clear() {
        m_refs.clear();
    }
}
