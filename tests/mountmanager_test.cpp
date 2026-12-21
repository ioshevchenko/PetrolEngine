#include "test_main.hpp"

#include "core/Math/Hash64.hpp"
#include "core/Package/DirectoryPackageSource.hpp"
#include "core/Package/MountManager.hpp"

#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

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

    class MemorySource : public IPackageSource {
    public:
        struct File {
            std::string bytes;
            bool readable = true;
        };

        void set(std::string_view path, std::string_view ext, std::string_view data,
                 bool readable = true) {
            files[{hash(std::string(path)), hash(std::string(ext))}] = File{std::string(data), readable};
        }

        PackageFormat format() const override { return PackageFormat::Bundle; }
        bool exists(uint64_t path, uint64_t ext) const override {
            return files.contains({path, ext});
        }
        bool has(uint64_t path, uint64_t ext) const override {
            return exists(path, ext);
        }
        std::optional<AssetData> read(uint64_t path, uint64_t ext) override {
            ++readCalls;
            const auto it = files.find({path, ext});
            if (it == files.end() || !it->second.readable) return std::nullopt;
            auto bytes = std::make_shared<std::vector<uint8_t>>(it->second.bytes.begin(),
                                                                it->second.bytes.end());
            return AssetData(std::span<const uint8_t>(*bytes), bytes);
        }
        std::vector<AssetRef> findByExtension(uint64_t ext) const override {
            std::vector<AssetRef> result;
            for (const auto& [key, file] : files)
                if (key.second == ext) result.push_back({key.first, ext, 0});
            return result;
        }
        void load(uint64_t) override {}
        void unload(uint64_t) override {}
        bool loaded(uint64_t) const override { return true; }
        bool package_exists(uint64_t) const override { return true; }

        std::map<std::pair<uint64_t, uint64_t>, File> files;
        std::atomic<int> readCalls{0};
    };

    class ListenerSource final : public MemorySource, public IMountStateListener {
    public:
        ListenerSource() { registerMountStateListener(this, this); }
        ~ListenerSource() override { unregisterMountStateListener(this); }

        void onMountEvent(const MountEvent& event) override {
            std::lock_guard lock(listenerMutex);
            events.push_back(event);
        }

        std::vector<MountEvent> snapshotEvents() const {
            std::lock_guard lock(listenerMutex);
            return events;
        }

    private:
        mutable std::mutex listenerMutex;
        std::vector<MountEvent> events;
    };

    std::string readText(const std::optional<AssetData>& data) {
        return bytes(data);
    }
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

TEST_CASE(resource_uri_parsing_normalizes_and_rejects_invalid) {
    const auto valid = parseResourceUri("mount://cstrike/materials\\brick//wall");
    CHECK(valid.ok());
    CHECK_EQ(valid.uri->mountId, std::string("cstrike"));
    CHECK_EQ(valid.uri->path, std::string("materials/brick/wall"));
    CHECK_EQ(valid.uri->toString(), std::string("mount://cstrike/materials/brick/wall"));

    CHECK(!parseResourceUri("").ok());
    CHECK(!parseResourceUri("mount://").ok());
    CHECK(!parseResourceUri("mount:///materials/x").ok());
    CHECK(!parseResourceUri("mount://cstrike/").ok());
    CHECK(!parseResourceUri("mount://cstrike/materials/../../secret").ok());
    CHECK(!parseResourceUri("mount://cstrike/materials/../secret").ok());
    CHECK(!parseResourceUri("cstrike/materials/x").ok());
    CHECK(parseResourceUri("mount://id//./a/./b").ok());
    CHECK_EQ(parseResourceUri("mount://id//./a/./b").uri->path, std::string("a/b"));

    std::string normalized;
    CHECK(normalizeResourcePath("\\A\\B//C", normalized));
    CHECK_EQ(normalized, std::string("A/B/C"));
    CHECK(!normalizeResourcePath("a/../b", normalized));
}

TEST_CASE(mount_manager_explicit_uri_selects_mount_independent_of_priority) {
    MountManager mounts;
    auto cstrike = std::make_shared<MemorySource>();
    auto hl2 = std::make_shared<MemorySource>();
    cstrike->set("maps/de_dust2", "scene", "cstrike-map");
    hl2->set("maps/de_dust2", "scene", "hl2-map");
    CHECK(mounts.mount("hl2", hl2, 100));
    CHECK(mounts.mount("cstrike", cstrike, 0));

    const auto explicitResult = mounts.resolve("mount://cstrike/maps/de_dust2", "scene");
    CHECK(explicitResult.found());
    CHECK_EQ(explicitResult.identity.mountId, std::string("cstrike"));
    CHECK_EQ(explicitResult.identity.path, std::string("maps/de_dust2"));
    CHECK_EQ(explicitResult.identity.pathHash, hash("maps/de_dust2"));
    CHECK_EQ(explicitResult.identity.extHash, hash("scene"));
    CHECK_EQ(readText(mounts.readResolved("mount://cstrike/maps/de_dust2", "scene")), "cstrike-map");

    const auto hl2Result = mounts.resolve("mount://hl2/maps/de_dust2", "scene");
    CHECK(hl2Result.found());
    CHECK_EQ(hl2Result.identity.mountId, std::string("hl2"));
    CHECK(hl2Result.identity.cacheKey() != explicitResult.identity.cacheKey());

    // Legacy implicit path follows active priority order (hl2 has higher priority).
    const auto legacy = mounts.resolve("maps/de_dust2", "scene");
    CHECK(legacy.found());
    CHECK_EQ(legacy.identity.mountId, std::string("hl2"));
}

TEST_CASE(mount_manager_explicit_uri_missing_or_disabled_does_not_fallback) {
    MountManager mounts;
    auto hl2 = std::make_shared<MemorySource>();
    auto cstrike = std::make_shared<MemorySource>();
    hl2->set("materials/brick/wall", "material", "hl2-wall");
    cstrike->set("materials/brick/wall", "material", "cstrike-wall");
    cstrike->set("materials/only_cstrike", "material", "only");
    CHECK(mounts.mount("hl2", hl2, 100));
    CHECK(mounts.mount("cstrike", cstrike, 0));

    const auto missingInExplicit = mounts.resolve("mount://cstrike/materials/not_there", "material");
    CHECK(!missingInExplicit.found());
    CHECK(missingInExplicit.status == ResourceResolveStatus::NotFound);
    CHECK(!mounts.resolve("mount://unknown/materials/brick/wall", "material").found());
    CHECK(mounts.resolve("mount://unknown/materials/brick/wall", "material").status ==
          ResourceResolveStatus::MountNotFound);
    CHECK(!mounts.resolve("mount://cstrike//../secret", "material").found());
    CHECK(mounts.resolve("mount://cstrike//../secret", "material").status ==
          ResourceResolveStatus::InvalidUri);

    CHECK(mounts.setEnabled("cstrike", false));
    const auto disabled = mounts.resolve("mount://cstrike/materials/brick/wall", "material");
    CHECK(!disabled.found());
    CHECK(disabled.status == ResourceResolveStatus::MountDisabled);
    // Disabled mount is also excluded from implicit resolution.
    const auto implicit = mounts.resolve("materials/brick/wall", "material");
    CHECK(implicit.found());
    CHECK_EQ(implicit.identity.mountId, std::string("hl2"));
}

TEST_CASE(mount_manager_parent_context_fallback_and_inheritance) {
    MountManager mounts;
    auto portal = std::make_shared<MemorySource>();
    auto hl2 = std::make_shared<MemorySource>();
    portal->set("maps/test", "scene", "portal-map");
    hl2->set("materials/wall", "material", "hl2-wall");
    hl2->set("textures/wall_d", "texture", "hl2-wall-d");
    portal->set("textures/portal_only", "texture", "portal-tex");
    CHECK(mounts.mount("hl2", hl2, 100));
    CHECK(mounts.mount("portal", portal, 0));

    const auto map = mounts.resolve("mount://portal/maps/test", "scene");
    CHECK(map.found());
    CHECK_EQ(map.identity.mountId, std::string("portal"));

    // Dependency absent in portal resolves via fallback in hl2.
    const auto wall = mounts.resolve("materials/wall", "material", map.asContext());
    CHECK(wall.found());
    CHECK_EQ(wall.identity.mountId, std::string("hl2"));
    CHECK_EQ(wall.identity.canonicalUri(), std::string("mount://hl2/materials/wall"));

    // Further dependency inherits the actual source (hl2) after fallback.
    const auto wallDiffuse = mounts.resolve("textures/wall_d", "texture", wall.asContext());
    CHECK(wallDiffuse.found());
    CHECK_EQ(wallDiffuse.identity.mountId, std::string("hl2"));
    CHECK_EQ(wallDiffuse.identity.cacheKey(), wallDiffuse.identity.cacheKey());

    // Direct request through hl2 canonical identity shares the same key as fallback.
    const auto direct = mounts.resolve("mount://hl2/textures/wall_d", "texture");
    CHECK(direct.found());
    CHECK_EQ(direct.identity.cacheKey(), wallDiffuse.identity.cacheKey());

    // Parent mount has priority over higher-priority unrelated mount.
    portal->set("materials/shared", "material", "portal-shared");
    hl2->set("materials/shared", "material", "hl2-shared");
    const auto shared = mounts.resolve("materials/shared", "material", map.asContext());
    CHECK(shared.found());
    CHECK_EQ(shared.identity.mountId, std::string("portal"));

    // Explicit URI in a dependency overrides parent context.
    const auto explicitDep = mounts.resolve("mount://hl2/materials/shared", "material", map.asContext());
    CHECK(explicitDep.found());
    CHECK_EQ(explicitDep.identity.mountId, std::string("hl2"));
}

TEST_CASE(mount_manager_legacy_priority_disable_remount_and_priority_change) {
    MountManager mounts;
    auto first = std::make_shared<MemorySource>();
    auto second = std::make_shared<MemorySource>();
    first->set("same/path", "texture", "first");
    second->set("same/path", "texture", "second");
    CHECK(mounts.mount("first", first, 0));
    CHECK(mounts.mount("second", second, 0));
    // Equal priority: most recent manual mount wins.
    CHECK_EQ(readText(mounts.readResolved("same/path", "texture")), "second");
    const uint64_t secondGen = mounts.findMount("second")->generation;
    const auto beforeDisable = mounts.resolve("mount://second/same/path", "texture");
    CHECK(beforeDisable.found());
    CHECK_EQ(beforeDisable.identity.generation, secondGen);

    CHECK(mounts.setPriority("first", 10));
    CHECK_EQ(readText(mounts.readResolved("same/path", "texture")), "first");

    CHECK(mounts.setEnabled("second", false));
    const auto hidden = mounts.resolve("mount://second/same/path", "texture");
    CHECK(!hidden.found());
    CHECK_EQ(readText(mounts.readResolved("same/path", "texture")), "first");

    CHECK(mounts.setEnabled("second", true));
    const auto reenabled = mounts.resolve("mount://second/same/path", "texture");
    CHECK(reenabled.found());
    CHECK(reenabled.identity.generation != secondGen);
    // Default legacy read still follows the active priority order.
    CHECK_EQ(readText(mounts.readResolved("same/path", "texture")), "first");

    // Remount with the same id and different content yields a new generation/key.
    CHECK(mounts.unmount("second"));
    auto replacement = std::make_shared<MemorySource>();
    replacement->set("same/path", "texture", "replacement");
    CHECK(mounts.mount("second", replacement, 0));
    const auto remounted = mounts.resolve("mount://second/same/path", "texture");
    CHECK(remounted.found());
    CHECK(remounted.identity.generation != reenabled.identity.generation);
    CHECK(remounted.identity.cacheKey() != reenabled.identity.cacheKey());
    CHECK_EQ(readText(mounts.readResolved("mount://second/same/path", "texture")), "replacement");
}

TEST_CASE(mount_manager_read_error_does_not_fall_back_to_other_mount) {
    MountManager mounts;
    auto broken = std::make_shared<MemorySource>();
    auto healthy = std::make_shared<MemorySource>();
    broken->set("textures/wall", "texture", "broken", /*readable=*/false);
    healthy->set("textures/wall", "texture", "healthy");
    CHECK(mounts.mount("broken", broken, 10));
    CHECK(mounts.mount("healthy", healthy, 0));

    ResolvedResource resolution;
    const auto data = mounts.readResolved("textures/wall", "texture", {}, &resolution);
    CHECK(!data);
    CHECK(resolution.status == ResourceResolveStatus::ReadError);
    CHECK_EQ(resolution.identity.mountId, std::string("broken"));
    CHECK_EQ(healthy->readCalls.load(), 0);

    // Explicit URI also reports the claim/read error and never falls back.
    const auto explicitData = mounts.readResolved("mount://broken/textures/wall", "texture");
    CHECK(!explicitData);
    CHECK_EQ(healthy->readCalls.load(), 0);
}

TEST_CASE(resource_identity_separates_mount_path_type_variant_and_generation) {
    auto cstrike = std::make_shared<MemorySource>();
    cstrike->set("materials/brick/wall", "material", "m");
    cstrike->set("materials/brick/wall", "texture", "t");
    auto hl2Source = std::make_shared<MemorySource>();
    hl2Source->set("materials/brick/wall", "material", "m");
    hl2Source->set("materials/brick/wall", "texture", "t");
    MountManager mounts2;
    CHECK(mounts2.mount("hl2", hl2Source, 0));
    CHECK(mounts2.mount("cstrike", cstrike, 0));
    const auto hl2 = mounts2.resolve("mount://hl2/materials/brick/wall", "material");
    const auto cs = mounts2.resolve("mount://cstrike/materials/brick/wall", "material");
    const auto samePathTexture = mounts2.resolve("mount://hl2/materials/brick/wall", "texture");
    CHECK(hl2.found() && cs.found() && samePathTexture.found());
    CHECK(hl2.identity.cacheKey() != cs.identity.cacheKey());
    CHECK(hl2.identity.cacheKey() != samePathTexture.identity.cacheKey());
    CHECK_EQ(hl2.identity.pathHash, samePathTexture.identity.pathHash);
    CHECK(hl2.identity.extHash != samePathTexture.identity.extHash);

    ResourceIdentity variant = hl2.identity;
    variant.variant = "srgb";
    CHECK(variant.cacheKey() != hl2.identity.cacheKey());
    ResourceIdentity nextGen = hl2.identity;
    nextGen.generation += 1;
    CHECK(nextGen.cacheKey() != hl2.identity.cacheKey());
}

TEST_CASE(mount_manager_listener_receives_lifecycle_and_parallel_contexts_stay_isolated) {
    MountManager mounts;
    auto listener = std::make_shared<ListenerSource>();
    listener->set("materials/wall", "material", "listener");
    CHECK(mounts.mount("listener", listener, 5));
    CHECK(mounts.setPriority("listener", 15));
    CHECK(mounts.setEnabled("listener", false));
    CHECK(mounts.setEnabled("listener", true));
    CHECK(mounts.unmount("listener"));
    const auto events = listener->snapshotEvents();
    CHECK(events.size() >= 5);
    CHECK(events.front().type == MountEvent::Type::Mounted);
    CHECK(events.front().id == "listener");
    CHECK(events.front().generation != 0);
    CHECK(events.back().type == MountEvent::Type::Unmounted);

    MountManager concurrent;
    auto portal = std::make_shared<MemorySource>();
    auto hl2 = std::make_shared<MemorySource>();
    auto cstrike = std::make_shared<MemorySource>();
    portal->set("materials/wall", "material", "portal-wall");
    hl2->set("materials/wall", "material", "hl2-wall");
    hl2->set("materials/only_hl2", "material", "hl2-only");
    cstrike->set("materials/wall", "material", "cs-wall");
    CHECK(concurrent.mount("hl2", hl2, 100));
    CHECK(concurrent.mount("portal", portal, 0));
    CHECK(concurrent.mount("cstrike", cstrike, 0));
    const auto portalCtx = concurrent.resolve("mount://portal/maps/test", "scene").asContext();
    const auto cstrikeCtx = concurrent.resolve("mount://cstrike/maps/de_dust2", "scene").asContext();

    std::atomic<int> failures{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t) {
        workers.emplace_back([&, t] {
            for (int i = 0; i < 500; ++i) {
                if ((t + i) % 2 == 0) {
                    const auto wall = concurrent.resolve("materials/wall", "material", portalCtx);
                    if (!wall.found() || wall.identity.mountId != "portal") ++failures;
                    const auto fallback = concurrent.resolve("materials/only_hl2", "material", portalCtx);
                    if (!fallback.found() || fallback.identity.mountId != "hl2") ++failures;
                } else {
                    const auto wall = concurrent.resolve("materials/wall", "material", cstrikeCtx);
                    if (!wall.found() || wall.identity.mountId != "cstrike") ++failures;
                }
            }
        });
    }
    for (auto& worker : workers) worker.join();
    CHECK_EQ(failures.load(), 0);
}
