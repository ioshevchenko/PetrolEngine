#include "test_main.hpp"

#include "core/Math/Hash64.hpp"
#include "core/Package/DirectoryPackageSource.hpp"
#include "core/Package/MountManager.hpp"

#include <chrono>
#include <fstream>
#include <future>
#include <stdexcept>

namespace {
    namespace fs = std::filesystem;
    using namespace core::package;

    uint64_t hash(const std::string& key) {
        return core::math::Hash64::hashString(key, 0);
    }

    class TestDirectory {
    public:
        TestDirectory() {
            const auto temp = fs::temp_directory_path();
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            for (unsigned attempt = 0; ; ++attempt) {
                path = temp / ("petrol-mounts-" + std::to_string(stamp) + "-" + std::to_string(attempt));
                if (fs::create_directory(path)) break;
            }
        }

        ~TestDirectory() {
            std::error_code error;
            fs::remove_all(path, error);
        }

        void write(const fs::path& relative, std::string_view contents) const {
            const auto filePath = path / relative;
            fs::create_directories(filePath.parent_path());
            std::ofstream file(filePath, std::ios::binary);
            if (!file.write(contents.data(), static_cast<std::streamsize>(contents.size())))
                throw std::runtime_error("Could not write mount fixture");
        }

        fs::path path;
    };

    std::string bytes(const std::optional<AssetData>& data) {
        return data ? std::string(data->begin(), data->end()) : std::string{};
    }

    class BaseSource : public IPackageSource {
    public:
        static constexpr uint64_t package = 7;

        PackageFormat format() const override { return PackageFormat::Bundle; }
        bool exists(uint64_t path, uint64_t ext) const override {
            return path == hash("lib/sound") && ext == hash("bank");
        }
        bool has(uint64_t path, uint64_t ext) const override { return exists(path, ext); }
        std::optional<AssetData> read(uint64_t path, uint64_t ext) override {
            if (!has(path, ext)) return std::nullopt;
            return AssetData(std::span<const uint8_t>(*m_data), m_data);
        }
        std::vector<AssetRef> findByExtension(uint64_t ext) const override {
            if (ext != hash("bank")) return {};
            return {{hash("lib/sound"), ext, 1}};
        }
        void load(uint64_t id) override { if (package_exists(id)) m_loaded = true; }
        void unload(uint64_t id) override { if (package_exists(id)) m_loaded = false; }
        bool loaded(uint64_t id) const override { return package_exists(id) && m_loaded; }
        bool package_exists(uint64_t id) const override { return id == package; }

    private:
        bool m_loaded = false;
        std::shared_ptr<const std::vector<uint8_t>> m_data =
            std::make_shared<const std::vector<uint8_t>>(std::initializer_list<uint8_t>{'b', 'a', 's', 'e'});
    };

    class BlockingSource final : public BaseSource {
    public:
        BlockingSource(std::promise<void>& readStarted, std::shared_future<void> finishRead)
            : m_readStarted(readStarted), m_finishRead(std::move(finishRead)) {}

        std::optional<AssetData> read(uint64_t path, uint64_t ext) override {
            m_readStarted.set_value();
            m_finishRead.wait();
            return BaseSource::read(path, ext);
        }

    private:
        std::promise<void>& m_readStarted;
        std::shared_future<void> m_finishRead;
    };
}

TEST_CASE(directory_source_indexes_normalized_mod_paths_and_owns_bytes) {
    TestDirectory files;
    files.write("ModName/Lib/Units/Example.UNIT", "override");
    files.write("ModName/Lib/Empty.UNIT", "");
    files.write("Ignored.UNIT", "not in a mod");

    const auto path = hash("lib/units/example");
    const auto ext = hash("unit");
    std::optional<AssetData> kept;
    {
        DirectoryPackageSource source(files.path, DirectoryPackageSource::Layout::ModOverrides);
        CHECK_EQ(source.format(), PackageFormat::Directory);
        CHECK(source.exists(path, ext));
        CHECK(source.has(path, ext));
        CHECK(!source.read(hash("modname/lib/units/example"), ext));
        CHECK(!source.read(hash("missing"), ext));
        CHECK(!source.exists(hash("ignored"), ext));
        CHECK_EQ(source.findByExtension(ext).size(), size_t{2});
        const auto empty = source.read(hash("lib/empty"), ext);
        CHECK(empty && empty->empty());
        kept = source.read(path, ext);
    }
    CHECK(fs::remove(files.path / "ModName/Lib/Units/Example.UNIT"));
    CHECK_EQ(bytes(kept), "override");
}

TEST_CASE(mount_manager_resolves_overlay_and_preserves_base_format) {
    TestDirectory files;
    files.write("Mod/Lib/Sound.BANK", "override");
    files.write("Mod/Lib/OverlayOnly.BANK", "new");
    MountManager mounts(PackageFormat::Bundle);
    const auto base = std::make_shared<BaseSource>();
    CHECK(mounts.mount("base_mount", base, 0));
    CHECK(mounts.mount("mod_overrides",
                       std::make_shared<DirectoryPackageSource>(files.path, DirectoryPackageSource::Layout::ModOverrides),
                       100));
    CHECK(!mounts.mount("mod_overrides", base, 200));
    CHECK_EQ(mounts.listMounts().front().id, "mod_overrides");
    CHECK_EQ(mounts.format(), PackageFormat::Bundle);

    const auto path = hash("lib/sound");
    const auto extra = hash("lib/overlayonly");
    const auto ext = hash("bank");
    const auto overlayData = mounts.read(path, ext);
    CHECK_EQ(bytes(overlayData), "override");
    CHECK(mounts.has(extra, ext));
    CHECK(mounts.exists(extra, ext));
    CHECK_EQ(mounts.findByExtension(ext).size(), size_t{2});

    CHECK(mounts.setEnabled("mod_overrides", false));
    CHECK(!mounts.isEnabled("mod_overrides"));
    CHECK(!mounts.has(extra, ext));
    CHECK(!mounts.exists(extra, ext));
    CHECK_EQ(mounts.findByExtension(ext).size(), size_t{1});
    const auto baseData = mounts.read(path, ext);
    CHECK_EQ(bytes(baseData), "base");

    CHECK(mounts.setEnabled("mod_overrides", true));
    CHECK_EQ(bytes(mounts.read(path, ext)), "override");
    CHECK(fs::remove(files.path / "Mod/Lib/Sound.BANK"));
    CHECK_EQ(bytes(mounts.read(path, ext)), "base");
    files.write("Mod/Lib/Sound.BANK", "override");
    CHECK(mounts.unmount("mod_overrides"));
    CHECK(!mounts.setEnabled("mod_overrides", true));
    CHECK_EQ(mounts.listMounts().size(), size_t{1});
    CHECK_EQ(bytes(mounts.read(path, ext)), "base");
    CHECK_EQ(bytes(overlayData), "override");
}

TEST_CASE(mount_manager_delegates_package_lifecycle_to_active_sources) {
    TestDirectory files;
    MountManager mounts;
    const auto base = std::make_shared<BaseSource>();
    CHECK(mounts.mount("base", base, 0, false));
    CHECK(mounts.mount("loose", std::make_shared<DirectoryPackageSource>(files.path), 100));

    const auto package = BaseSource::package;
    CHECK(!mounts.package_exists(package));
    CHECK(!mounts.loaded(package));
    mounts.load(package);
    CHECK(!base->loaded(package));
    CHECK(mounts.setEnabled("base", true));
    CHECK(mounts.package_exists(package));
    mounts.load(package);
    CHECK(mounts.loaded(package));
    mounts.unload(package);
    CHECK(!mounts.loaded(package));
    CHECK(!mounts.package_exists(package + 1));
}

TEST_CASE(mount_manager_allows_unmount_during_an_in_flight_read) {
    using namespace std::chrono_literals;
    const auto path = hash("lib/sound");
    const auto ext = hash("bank");
    std::promise<void> readStarted;
    std::promise<void> finishRead;
    auto started = readStarted.get_future();

    MountManager mounts;
    auto source = std::make_shared<BlockingSource>(readStarted, finishRead.get_future().share());
    std::weak_ptr<IPackageSource> sourceLifetime(source);
    CHECK(mounts.mount("base", std::move(source), 0));
    auto reading = std::async(std::launch::async, [&] { return mounts.read(path, ext); });
    CHECK(started.wait_for(2s) == std::future_status::ready);
    auto unmounting = std::async(std::launch::async, [&] { return mounts.unmount("base"); });
    CHECK(unmounting.wait_for(2s) == std::future_status::ready);
    CHECK(!sourceLifetime.expired());
    finishRead.set_value();
    CHECK(unmounting.get());
    CHECK_EQ(bytes(reading.get()), "base");
    CHECK(sourceLifetime.expired());
    CHECK(!mounts.read(path, ext));
}
