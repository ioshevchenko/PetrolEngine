#include "PackageManager.hpp"
#include "../Package/GameMountRegistry.hpp"
#include "../Package/MountManager.hpp"

#include <stdexcept>

namespace core::manager {
    PackageManager::PackageManager(std::unique_ptr<package::IPackageSource> source)
      : m_source(std::move(source))
    {
        if (!m_source)
            throw std::invalid_argument("PackageManager requires a package source");
        if (auto* mounts = dynamic_cast<package::MountManager*>(m_source.get()))
            m_gameMounts = std::make_unique<package::GameMountRegistry>(*mounts);
    }

    PackageManager::~PackageManager() = default;

    package::PackageFormat PackageManager::format() const {
        return m_source->format();
    }

    package::MountManager* PackageManager::mountManager() const {
        return dynamic_cast<package::MountManager*>(m_source.get());
    }

    void PackageManager::load(uint64_t package_hash) {
        if (m_read_hook) m_read_hook();
        m_source->load(package_hash);
        if (m_package_loaded_hook) m_package_loaded_hook();
    }

    void PackageManager::setPackageLoadedHook(PackageLoadedHook hook) {
        m_package_loaded_hook = std::move(hook);
        if (m_package_loaded_hook) m_package_loaded_hook();
    }

    bool PackageManager::loaded(uint64_t package_hash) const {
        return m_source->loaded(package_hash);
    }

    bool PackageManager::package_exists(uint64_t package_hash) const {
        return m_source->package_exists(package_hash);
    }

    void PackageManager::unload(const uint64_t package) {
        m_source->unload(package);
    }

    bool PackageManager::exists_in_db(uint64_t path_hash, uint64_t ext_hash) const {
        return m_source->exists(path_hash, ext_hash);
    }

    bool PackageManager::has(uint64_t path_hash, uint64_t ext_hash) const {
        return m_source->has(path_hash, ext_hash);
    }

    std::optional<package::AssetData> PackageManager::read(uint64_t path, uint64_t ext) {
        if (m_read_hook) m_read_hook();
        return m_source->read(path, ext);
    }

    std::vector<package::AssetRef> PackageManager::findByExtension(uint64_t ext_hash) const {
        return m_source->findByExtension(ext_hash);
    }
}
