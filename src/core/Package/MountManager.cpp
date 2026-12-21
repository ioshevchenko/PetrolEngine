#include "MountManager.hpp"
#include "DirectoryPackageSource.hpp"
#include "../Math/Hash64.hpp"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace core::package {

    namespace {
        namespace fs = std::filesystem;
        constexpr std::string_view directoryPrefix = "directory/";

        std::string directoryId(std::string_view name) {
            return std::string(directoryPrefix).append(name);
        }

        uint64_t nextMountGeneration() {
            static std::atomic<uint64_t> next{1};
            return next.fetch_add(1, std::memory_order_relaxed);
        }

        struct ListenerTable {
            std::mutex mutex;
            std::unordered_map<const IPackageSource*, IMountStateListener*> listeners;
        };

        ListenerTable& listenerTable() {
            static auto* table = new ListenerTable();
            return *table;
        }
    }

    void registerMountStateListener(const IPackageSource* source,
                                    IMountStateListener* listener) noexcept {
        if (!source || !listener) return;
        auto& table = listenerTable();
        std::lock_guard lock(table.mutex);
        table.listeners.insert_or_assign(source, listener);
    }

    void unregisterMountStateListener(const IPackageSource* source) noexcept {
        if (!source) return;
        auto& table = listenerTable();
        std::lock_guard lock(table.mutex);
        table.listeners.erase(source);
    }

    IMountStateListener* findMountStateListener(const IPackageSource* source) noexcept {
        if (!source) return nullptr;
        auto& table = listenerTable();
        std::lock_guard lock(table.mutex);
        const auto it = table.listeners.find(source);
        return it == table.listeners.end() ? nullptr : it->second;
    }

    MountManager::MountManager(PackageFormat format, std::optional<DirectoryOverlays> overlays)
        : m_format(format), m_overlays(std::move(overlays)) {}

    bool MountManager::mount(std::string id, std::shared_ptr<IPackageSource> source, int priority, bool enabled) {
        if (!source || source.get() == this || id.starts_with(directoryPrefix)) return false;

        MountEvent event;
        {
            std::lock_guard lock(m_mutex);
            if (std::ranges::find(m_mounts, id, &Mount::id) != m_mounts.end()) return false;
            const auto position = std::ranges::lower_bound(m_mounts, priority, std::ranges::greater{}, &Mount::priority);
            const uint64_t generation = nextMountGeneration();
            const uint64_t sequence = ++m_sequence;
            ++m_revision;
            m_mounts.insert(position, Mount{id, priority, enabled, source, false, generation, sequence});
            event = {MountEvent::Type::Mounted, id, priority, enabled, generation, m_revision, sequence};
        }
        notifyListener(source, event);
        return true;
    }

    bool MountManager::unmount(std::string_view id) {
        std::shared_ptr<IPackageSource> removed;
        MountEvent event;
        {
            std::lock_guard lock(m_mutex);
            const auto it = std::ranges::find(m_mounts, id, &Mount::id);
            if (it == m_mounts.end()) return false;
            removed = std::move(it->source);
            event = {MountEvent::Type::Unmounted, it->id, it->priority, false,
                     it->generation, ++m_revision, ++m_sequence};
            m_mounts.erase(it);
        }
        notifyListener(removed, event);
        return true;
    }

    bool MountManager::setEnabled(std::string_view id, bool enabled) {
        std::shared_ptr<IPackageSource> source;
        MountEvent event;
        {
            std::lock_guard lock(m_mutex);
            const auto it = std::ranges::find(m_mounts, id, &Mount::id);
            if (it == m_mounts.end()) return false;
            if (it->enabled == enabled) return true;
            it->enabled = enabled;
            // Re-enabling uses a fresh generation so stale source-backed caches are
            // not served after a disable period.
            it->generation = nextMountGeneration();
            source = it->source;
            event = {MountEvent::Type::EnabledChanged, it->id, it->priority, it->enabled,
                     it->generation, ++m_revision, ++m_sequence};
        }
        notifyListener(source, event);
        return true;
    }

    bool MountManager::setPriority(std::string_view id, int priority) {
        std::shared_ptr<IPackageSource> source;
        MountEvent event;
        {
            std::lock_guard lock(m_mutex);
            const auto it = std::ranges::find(m_mounts, id, &Mount::id);
            if (it == m_mounts.end()) return false;
            if (it->priority == priority) return true;
            Mount moved = std::move(*it);
            m_mounts.erase(it);
            moved.priority = priority;
            const auto position = std::ranges::lower_bound(m_mounts, priority, std::ranges::greater{}, &Mount::priority);
            m_mounts.insert(position, std::move(moved));
            const auto stored = std::ranges::find(m_mounts, id, &Mount::id);
            source = stored->source;
            event = {MountEvent::Type::PriorityChanged, stored->id, stored->priority, stored->enabled,
                     stored->generation, ++m_revision, ++m_sequence};
        }
        notifyListener(source, event);
        return true;
    }

    bool MountManager::isEnabled(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        const auto it = std::ranges::find(m_mounts, id, &Mount::id);
        return it != m_mounts.end() && it->enabled;
    }

    bool MountManager::isMounted(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        return std::ranges::find(m_mounts, id, &Mount::id) != m_mounts.end();
    }

    std::vector<MountManager::Mount> MountManager::listMounts() const {
        std::lock_guard lock(m_mutex);
        return m_mounts;
    }

    std::optional<MountManager::Mount> MountManager::findMount(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        const auto it = std::ranges::find(m_mounts, id, &Mount::id);
        if (it == m_mounts.end()) return std::nullopt;
        return *it;
    }

    uint64_t MountManager::revision() const {
        std::lock_guard lock(m_mutex);
        return m_revision;
    }

    void MountManager::notifyListener(const std::shared_ptr<IPackageSource>& source,
                                      const MountEvent& event) const {
        if (!source) return;
        if (auto* listener = findMountStateListener(source.get()))
            listener->onMountEvent(event);
    }

    void MountManager::reloadDirectoryOverlays() {
        if (!m_overlays) return;
        std::lock_guard scanLock(m_overlayScanMutex);

        std::vector<Mount> replacement;
        const auto root = std::ranges::find_if(m_overlays->roots, [](const fs::path& path) {
            return fs::is_directory(path);
        });
        if (root != m_overlays->roots.end()) {
            const std::vector<std::string_view> extensions(m_overlays->allowedExtensions.begin(),
                                                           m_overlays->allowedExtensions.end());
            for (const auto& entry : fs::directory_iterator(*root)) {
                if (!fs::is_directory(entry.symlink_status())) continue;

                const auto name = entry.path().filename().u8string();
                auto source = std::make_shared<DirectoryPackageSource>(entry.path(),
                    DirectoryPackageSource::Layout::RootRelative, extensions);
                replacement.push_back({directoryId(std::string(name.begin(), name.end())),
                                       m_overlays->priority, true, std::move(source), true,
                                       nextMountGeneration(), 0});
            }
            std::ranges::sort(replacement, {}, &Mount::id);
        }

        {
            std::lock_guard lock(m_mutex);
            std::ranges::copy_if(m_mounts, std::back_inserter(replacement), [](const Mount& mount) {
                return !mount.directoryOverlay;
            });
            std::ranges::stable_sort(replacement, std::ranges::greater{}, &Mount::priority);
            const uint64_t sequence = ++m_sequence;
            for (auto& mount : replacement) {
                if (mount.directoryOverlay && mount.sequence == 0) mount.sequence = sequence;
            }
            ++m_revision;
            m_mounts.swap(replacement);
        }
    }

    bool MountManager::setDirectoryOverlayEnabled(std::string_view name, bool enabled) {
        return setEnabled(directoryId(name), enabled);
    }

    std::vector<MountManager::DirectoryOverlayInfo> MountManager::listDirectoryOverlays() const {
        std::vector<DirectoryOverlayInfo> result;
        for (const auto& mount : listMounts()) {
            if (!mount.directoryOverlay) continue;

            const auto directory = std::static_pointer_cast<DirectoryPackageSource>(mount.source);
            result.push_back({mount.id.substr(directoryPrefix.size()), mount.enabled, directory->listFiles()});
        }
        return result;
    }

    std::vector<std::shared_ptr<IPackageSource>> MountManager::activeSources() const {
        std::lock_guard lock(m_mutex);
        std::vector<std::shared_ptr<IPackageSource>> sources;
        sources.reserve(m_mounts.size());
        for (const auto& mount : m_mounts) {
            if (mount.enabled) sources.push_back(mount.source);
        }
        return sources;
    }

    std::vector<MountManager::Candidate> MountManager::snapshotCandidates() const {
        std::lock_guard lock(m_mutex);
        std::vector<Candidate> result;
        result.reserve(m_mounts.size());
        for (const auto& mount : m_mounts) {
            result.push_back({mount.id, mount.priority, mount.enabled, mount.source,
                              mount.directoryOverlay, mount.generation, mount.sequence});
        }
        return result;
    }

    ResolvedResource MountManager::resolveParsed(const ResourceUri& uri,
                                                 uint64_t extHash,
                                                 const ResourceResolveContext& context,
                                                 bool explicitUri) const {
        const auto candidates = snapshotCandidates();
        const uint64_t pathHash = math::Hash64::hashString(std::string(uri.path), 0);

        auto makeResolved = [&](const Candidate& candidate) {
            ResolvedResource result;
            result.status = ResourceResolveStatus::Found;
            result.identity.mountId = candidate.id;
            result.identity.generation = candidate.generation;
            result.identity.path = uri.path;
            result.identity.pathHash = pathHash;
            result.identity.extHash = extHash;
            result.source = candidate.source;
            return result;
        };

        if (explicitUri) {
            const auto it = std::ranges::find(candidates, uri.mountId, &Candidate::id);
            if (it == candidates.end()) {
                ResolvedResource result;
                result.status = ResourceResolveStatus::MountNotFound;
                result.error = "mount not found: " + uri.mountId;
                return result;
            }
            if (!it->enabled) {
                ResolvedResource result;
                result.status = ResourceResolveStatus::MountDisabled;
                result.error = "mount disabled: " + uri.mountId;
                return result;
            }
            if (!it->source || !it->source->has(pathHash, extHash)) {
                ResolvedResource result;
                result.status = ResourceResolveStatus::NotFound;
                result.identity.mountId = it->id;
                result.identity.generation = it->generation;
                result.identity.path = uri.path;
                result.identity.pathHash = pathHash;
                result.identity.extHash = extHash;
                return result;
            }
            return makeResolved(*it);
        }

        const std::string& parentMountId = context.parent.mountId;
        if (!parentMountId.empty()) {
            const auto parent = std::ranges::find(candidates, parentMountId, &Candidate::id);
            if (parent != candidates.end() && parent->enabled && parent->source &&
                parent->source->has(pathHash, extHash)) {
                return makeResolved(*parent);
            }
        }

        for (const auto& candidate : candidates) {
            if (!candidate.enabled || !candidate.source) continue;
            if (!parentMountId.empty() && candidate.id == parentMountId) continue;
            if (candidate.source->has(pathHash, extHash))
                return makeResolved(candidate);
        }

        ResolvedResource result;
        result.status = ResourceResolveStatus::NotFound;
        result.identity.path = uri.path;
        result.identity.pathHash = pathHash;
        result.identity.extHash = extHash;
        return result;
    }

    ResolvedResource MountManager::resolveWithExtensionHash(std::string_view pathOrUri,
                                                            uint64_t extHash,
                                                            const ResourceResolveContext& context) const {
        if (hasMountScheme(pathOrUri)) {
            const auto parsed = parseResourceUri(pathOrUri);
            if (!parsed.ok()) {
                ResolvedResource result;
                result.status = ResourceResolveStatus::InvalidUri;
                result.error = "invalid mount URI";
                return result;
            }
            return resolveParsed(*parsed.uri, extHash, context, true);
        }

        ResourceUri uri;
        uri.path = std::string(pathOrUri);
        return resolveParsed(uri, extHash, context, false);
    }

    ResolvedResource MountManager::resolve(std::string_view pathOrUri,
                                           std::string_view extension,
                                           const ResourceResolveContext& context) const {
        return resolveWithExtensionHash(pathOrUri,
                                       math::Hash64::hashString(std::string(extension), 0),
                                       context);
    }

    ResolvedResource MountManager::resolveHash(uint64_t pathHash, uint64_t extHash,
                                               const ResourceResolveContext& context) const {
        const auto candidates = snapshotCandidates();
        auto makeResolved = [&](const Candidate& candidate) {
            ResolvedResource result;
            result.status = ResourceResolveStatus::Found;
            result.identity.mountId = candidate.id;
            result.identity.generation = candidate.generation;
            result.identity.pathHash = pathHash;
            result.identity.extHash = extHash;
            result.source = candidate.source;
            return result;
        };

        const std::string& parentMountId = context.parent.mountId;
        if (!parentMountId.empty()) {
            const auto parent = std::ranges::find(candidates, parentMountId, &Candidate::id);
            if (parent != candidates.end() && parent->enabled && parent->source &&
                parent->source->has(pathHash, extHash)) {
                return makeResolved(*parent);
            }
        }
        for (const auto& candidate : candidates) {
            if (!candidate.enabled || !candidate.source) continue;
            if (!parentMountId.empty() && candidate.id == parentMountId) continue;
            if (candidate.source->has(pathHash, extHash)) return makeResolved(candidate);
        }
        ResolvedResource result;
        result.status = ResourceResolveStatus::NotFound;
        result.identity.pathHash = pathHash;
        result.identity.extHash = extHash;
        return result;
    }

    std::optional<AssetData> MountManager::readResolved(std::string_view pathOrUri,
                                                        std::string_view extension,
                                                        const ResourceResolveContext& context,
                                                        ResolvedResource* resolution) {
        ResolvedResource resolved = resolve(pathOrUri, extension, context);
        if (!resolved.found()) {
            if (resolution) *resolution = std::move(resolved);
            return std::nullopt;
        }
        auto data = resolved.source->read(resolved.identity.pathHash, resolved.identity.extHash);
        if (!data) {
            // The source claimed the resource but could not produce bytes. This may be
            // an I/O/decode failure or an absent raw payload (for example a provider-only
            // entry); do not silently substitute a different mount.
            resolved.status = ResourceResolveStatus::ReadError;
            resolved.error = "source could not read resolved resource";
            if (resolution) *resolution = std::move(resolved);
            return std::nullopt;
        }
        resolved.status = ResourceResolveStatus::Found;
        if (resolution) *resolution = std::move(resolved);
        return data;
    }

    bool MountManager::exists(uint64_t pathHash, uint64_t extHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->exists(pathHash, extHash); });
    }

    bool MountManager::has(uint64_t pathHash, uint64_t extHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->has(pathHash, extHash); });
    }

    std::optional<AssetData> MountManager::read(uint64_t pathHash, uint64_t extHash) {
        for (const auto& source : activeSources()) {
            if (auto asset = source->read(pathHash, extHash)) return asset;
        }
        return std::nullopt;
    }

    std::vector<AssetRef> MountManager::findByExtension(uint64_t extHash) const {
        std::vector<AssetRef> result;
        std::unordered_set<uint64_t> seen;
        for (const auto& source : activeSources()) {
            for (const auto& asset : source->findByExtension(extHash)) {
                if (seen.insert(asset.path_hash).second) result.push_back(asset);
            }
        }
        return result;
    }

    void MountManager::load(uint64_t packageHash) {
        for (const auto& source : activeSources()) source->load(packageHash);
    }

    void MountManager::unload(uint64_t packageHash) {
        for (const auto& source : activeSources()) source->unload(packageHash);
    }

    bool MountManager::loaded(uint64_t packageHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->loaded(packageHash); });
    }

    bool MountManager::package_exists(uint64_t packageHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->package_exists(packageHash); });
    }

} // namespace core::package
