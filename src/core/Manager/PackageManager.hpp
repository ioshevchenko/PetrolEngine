#ifndef PETROLENGINE_PACKAGEMANAGER_HPP
#define PETROLENGINE_PACKAGEMANAGER_HPP
#include <functional>
#include <utility>
#include <memory>
#include <optional>
#include <vector>

#include "../Singleton.hpp"
#include "../Idstring.hpp"
#include "../Package/IPackageSource.hpp"

namespace core::package { class GameMountRegistry; class MountManager; }

namespace core::manager {
    class PackageManager: public Singleton<PackageManager> {
    public:
        explicit PackageManager(std::unique_ptr<package::IPackageSource> source);
        ~PackageManager();

        [[nodiscard]] package::PackageFormat format() const;

        // Lua API
        void load(uint64_t package);         // открыть бандл
        [[nodiscard]] bool package_exists(uint64_t package_hash) const;

        void unload(uint64_t package);       // закрыть бандл
        [[nodiscard]] bool loaded(uint64_t package) const; // загружен ли
        [[nodiscard]] bool has(uint64_t path_hash, uint64_t ext_hash) const; // есть ли файл в загруженных

        // DB API — проверка существования в базе (без учёта загруженных бандлов)
        [[nodiscard]] bool exists_in_db(uint64_t path_hash, uint64_t ext_hash) const;

        // Engine API
        [[nodiscard]] std::optional<package::AssetData> read(uint64_t path, uint64_t hash);
        // Worker I/O goes directly through the thread-safe source, without the
        // main-thread read hook. Join workers before destroying PackageManager.
        [[nodiscard]] package::IPackageSource& packageSource() { return *m_source; }
        [[nodiscard]] const package::IPackageSource& packageSource() const { return *m_source; }
        [[nodiscard]] package::MountManager* mountManager() const;
        [[nodiscard]] package::GameMountRegistry* gameMounts() { return m_gameMounts.get(); }
        [[nodiscard]] std::vector<package::AssetRef> findByExtension(uint64_t ext_hash) const;

        // Run after package loads and once on registration to process packages already mounted.
        using PackageLoadedHook = std::function<void()>;
        void setPackageLoadedHook(PackageLoadedHook hook);

        // Called on every asset read/package load. The engine uses it to keep network links alive
        // during the synchronous level load (core cannot depend on the network module).
        using ReadHook = std::function<void()>;
        void setReadHook(ReadHook h) { m_read_hook = std::move(h); }
        ReadHook exchangeReadHook(ReadHook h) { return std::exchange(m_read_hook, std::move(h)); }

    private:
        std::unique_ptr<package::IPackageSource> m_source;
        std::unique_ptr<package::GameMountRegistry> m_gameMounts;

        PackageLoadedHook m_package_loaded_hook;
        ReadHook m_read_hook;
    };
}

#endif
