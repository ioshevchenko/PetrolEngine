#include "test_main.hpp"
#include "core/Package/GameDiscovery.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "core/Package/MountManager.hpp"


#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>

using namespace core::package;

namespace {
    namespace fs = std::filesystem;

    struct TempDirectory {
        fs::path path = fs::temp_directory_path() /
            ("petrol_game_mounts_" + std::to_string(std::random_device{}()));

        TempDirectory() {
            if (!fs::create_directory(path)) throw std::runtime_error("game mounts fixture directory already exists");
        }

        ~TempDirectory() {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    };

    void writeText(const fs::path& path, std::string_view text) {
        fs::create_directories(path.parent_path());
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(path, std::ios::binary);
        out << text;
    }

    struct MountCalls {
        int initialize = 0;
        int mount = 0;
        int unmount = 0;
    };

    class ProbeMount final : public IGameMount {
    public:
        ProbeMount(std::string id, MountCalls& calls, uint32_t appId = 0, bool failMount = false)
            : m_id(std::move(id)), m_calls(calls), m_appId(appId), m_failMount(failMount) {}

        std::string_view id() const override { return m_id; }
        std::string_view title() const override { return m_id; }
        uint32_t steamAppId() const override { return m_appId; }
        bool isInstalled() const override { return !m_directory.empty(); }
        const fs::path& installDirectory() const override { return m_directory; }

        void initialize(const GameDiscoveryContext& ctx) override {
            ++m_calls.initialize;
            auto directory = ctx.overridePath(m_id);
            if (!directory) directory = ctx.getAppDirectory(m_appId);
            m_directory = directory.value_or(fs::path{});
        }

        std::shared_ptr<IPackageSource> mount() override {
            ++m_calls.mount;
            if (m_failMount) return {};
            return std::make_shared<MountManager>();
        }

        void unmount() noexcept override { ++m_calls.unmount; }

    private:
        std::string m_id;
        MountCalls& m_calls;
        uint32_t m_appId;
        bool m_failMount = false;
        fs::path m_directory;
    };

    bool containsId(const std::vector<std::string>& ids, std::string_view id) {
        for (const auto& value : ids) {
            if (value == id) return true;
        }
        return false;
    }
}

TEST_CASE(game_discovery_provider_seam_and_absent_provider) {
    TempDirectory temp;
    const auto root = temp.path / "root";
    const auto library = root / "libraries/main";
    const auto game = library / "Game7";
    fs::create_directories(game);

    struct TestProvider final : GameDiscoveryProvider {
        std::string_view configRootKey() const override { return "testRoot"; }
        std::vector<fs::path> discoverLibraryRoots(const fs::path& configuredRoot) const override {
            if (configuredRoot.empty()) return {};
            return {configuredRoot / "libraries/main"};
        }
        std::optional<fs::path> findAppDirectory(
            uint32_t appId, const std::vector<fs::path>& libraries) const override {
            if (appId != 7) return std::nullopt;
            for (const auto& libraryRoot : libraries) {
                const auto candidate = libraryRoot / "Game7";
                std::error_code ec;
                if (fs::is_directory(candidate, ec)) return candidate;
            }
            return std::nullopt;
        }
    };

    GameDiscoveryProviderRegistry::instance().registerProvider(
        "test-discovery", std::make_shared<TestProvider>());
    {
        const GameDiscoveryContext ctx(root);
        CHECK(ctx.isAppInstalled(7));
        CHECK_EQ(ctx.getAppDirectory(7), game);
        CHECK(!ctx.isAppInstalled(8));
    }
    CHECK(GameDiscoveryProviderRegistry::instance().unregisterProvider("test-discovery"));
    const GameDiscoveryContext absent(root);
    CHECK(!absent.isAppInstalled(7));
}

TEST_CASE(game_mount_registry_discovery_and_lifecycle) {
    TempDirectory temp;
    GameDiscoveryContext ctx(temp.path);
    ctx.setOverridePath("demo", temp.path);
    MountManager manager;
    MountCalls calls;
    {
        GameMountRegistry registry(manager);
        CHECK(registry.registerMount(std::make_unique<ProbeMount>("demo", calls)));
        CHECK(!registry.registerMount(std::make_unique<ProbeMount>("demo", calls)));
        CHECK(!registry.enableMount("demo"));
        registry.discoverAll(ctx);
        CHECK_EQ(calls.initialize, 1);
        CHECK_EQ(calls.mount, 0);
        CHECK(manager.listMounts().empty());
        CHECK(manager.mount("demo", std::make_shared<MountManager>(), 0));
        CHECK(!registry.enableMount("demo"));
        CHECK_EQ(calls.unmount, 1);
        CHECK(manager.unmount("demo"));
        CHECK(registry.enableMount("demo", 42));
        CHECK(registry.enableMount("demo", 42));
        CHECK_EQ(calls.mount, 2);
        const auto list = manager.listMounts();
        CHECK(!list.empty() && list.front().priority == 42);
        CHECK(registry.disableMount("demo"));
        CHECK(registry.disableMount("demo"));
        CHECK_EQ(calls.unmount, 2);
        CHECK(!registry.sourceFor("demo"));
        CHECK(registry.enableMount("demo"));
    }
    CHECK_EQ(calls.unmount, 3);
    CHECK(manager.listMounts().empty());
}

TEST_CASE(game_mount_registry_apply_config_reports_missing_and_uninstalled_required_mounts) {
    TempDirectory temp;
    GameDiscoveryContext ctx(temp.path);
    ctx.setOverridePath("installed", temp.path);
    MountManager manager;
    MountCalls installedCalls;
    MountCalls uninstalledCalls;
    GameMountRegistry registry(manager);
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("installed", installedCalls)));
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("uninstalled", uninstalledCalls)));

    registry.setMountRequired("unregistered");
    registry.setMountRequired("uninstalled");
    registry.setMountRequired("installed");
    CHECK(registry.isMountRequired("unregistered"));
    CHECK(registry.isMountRequired("uninstalled"));
    CHECK(registry.isMountRequired("installed"));
    registry.discoverAll(ctx);

    const auto unavailable = registry.applyConfig();
    CHECK_EQ(unavailable.size(), size_t(2));
    CHECK(containsId(unavailable, "unregistered"));
    CHECK(containsId(unavailable, "uninstalled"));
    CHECK_EQ(installedCalls.mount, 1);
    CHECK_EQ(uninstalledCalls.mount, 0);
    CHECK(registry.sourceFor("installed") != nullptr);

    registry.setMountRequired("unregistered", false);
    registry.setMountRequired("uninstalled", false);
    const auto remaining = registry.applyConfig();
    CHECK(remaining.empty());
    CHECK(registry.isMountRequired("installed"));
}

TEST_CASE(game_mount_registry_apply_config_reports_required_activation_failure) {
    TempDirectory temp;
    GameDiscoveryContext ctx(temp.path);
    ctx.setOverridePath("broken", temp.path);
    MountManager manager;
    MountCalls calls;
    GameMountRegistry registry(manager);
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("broken", calls, 0, true)));
    registry.setMountRequired("broken");
    registry.discoverAll(ctx);

    const auto unavailable = registry.applyConfig();
    CHECK_EQ(unavailable.size(), size_t(1));
    CHECK(containsId(unavailable, "broken"));
    CHECK_EQ(calls.mount, 1);
    CHECK_EQ(calls.unmount, 1);
    CHECK(!registry.sourceFor("broken"));
}

TEST_CASE(game_mount_registry_required_mount_cannot_be_disabled) {
    TempDirectory temp;
    GameDiscoveryContext ctx(temp.path);
    ctx.setOverridePath("demo", temp.path);
    MountManager manager;
    MountCalls calls;
    GameMountRegistry registry(manager);
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("demo", calls)));
    registry.setMountRequired("demo");
    registry.discoverAll(ctx);
    CHECK(registry.applyConfig().empty());
    CHECK_EQ(calls.mount, 1);
    const auto statuses = registry.listMounts();
    CHECK(!statuses.empty() && statuses.front().mounted && statuses.front().required);
    CHECK(!registry.disableMount("demo"));
    CHECK(registry.sourceFor("demo") != nullptr);
    CHECK_EQ(calls.unmount, 0);
}

TEST_CASE(game_mount_registry_loads_legacy_root_key_without_discovery_provider) {
    GameDiscoveryProviderRegistry::instance().unregisterProvider("steam");
    GameDiscoveryProviderRegistry::instance().unregisterProvider("test-discovery");
    TempDirectory temp;
    const auto configFile = temp.path / "mounts.json";
    const auto steamRoot = temp.path / "steam";
    const auto library = temp.path / "library";
    const auto game = temp.path / "game";
    fs::create_directories(game);
    writeText(configFile,
              "{\"steamRoot\":\"" + steamRoot.generic_string() +
              "\",\"libraryPaths\":[\"" + library.generic_string() +
              "\"],\"mounts\":[{\"id\":\"demo\",\"enabled\":true,\"path\":\"" +
              game.generic_string() + "\"}]}");

    MountManager manager;
    MountCalls calls;
    GameMountRegistry registry(manager);
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("demo", calls)));
    registry.loadConfig(configFile);
    registry.discoverAll();
    CHECK_EQ(calls.mount, 0);
    const auto statuses = registry.listMounts();
    CHECK(statuses.size() == 1 && statuses.front().installed);
    CHECK(statuses.size() == 1 &&
          statuses.front().installDir.lexically_normal() == game.lexically_normal());
    CHECK(registry.applyConfig().empty());
    CHECK_EQ(calls.mount, 1);

    const auto savedFile = temp.path / "saved.json";
    registry.saveConfig(savedFile);
    std::ifstream savedInput(savedFile, std::ios::binary);
    const std::string savedText{std::istreambuf_iterator<char>(savedInput), {}};
    CHECK(savedText.find("\"steamRoot\"") != std::string::npos);
    CHECK(savedText.find(library.generic_string()) != std::string::npos);

    const char* invalidConfigs[] = {
        R"({"steamRoot":123})",
        R"({"steamRoot":"a","otherRoot":"b"})",
        R"({"unknownKey":"x"})",
        R"({"steamRoot":"a",})"
    };
    for (const char* invalid : invalidConfigs) {
        writeText(configFile, invalid);
        bool rejected = false;
        try {
            registry.loadConfig(configFile);
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        CHECK(rejected);
    }
    CHECK(registry.sourceFor("demo") != nullptr);
}

TEST_CASE(game_mount_registry_mounts_json_round_trip) {
    TempDirectory temp;
    const auto configFile = temp.path / "mounts.json";
    const auto installDir = temp.path / fs::path(u8"unpacked \u00e9 \U0001f4e6");
    fs::create_directories(installDir);
    MountCalls firstCalls;
    MountCalls secondCalls;
    {
        MountManager manager;
        GameMountRegistry registry(manager);
        CHECK(registry.registerMount(std::make_unique<ProbeMount>("demo", firstCalls)));
        CHECK(registry.registerMount(std::make_unique<ProbeMount>("disabled", secondCalls)));
        registry.setOverridePath("demo", installDir);
        registry.setOverridePath("disabled", temp.path);
        registry.discoverAll(GameDiscoveryContext(temp.path));
        CHECK(registry.enableMount("demo"));
        CHECK(registry.enableMount("disabled"));
        CHECK(registry.disableMount("disabled"));
        registry.saveConfig(configFile);
        registry.saveConfig(configFile);
    }

    MountCalls restoredCalls;
    MountManager manager;
    GameMountRegistry registry(manager);
    registry.loadConfig(configFile);
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("demo", restoredCalls)));
    CHECK(registry.registerMount(std::make_unique<ProbeMount>("disabled", secondCalls)));
    registry.discoverAll(GameDiscoveryContext(temp.path));
    CHECK_EQ(restoredCalls.mount, 0);
    CHECK(registry.applyConfig().empty());
    CHECK_EQ(restoredCalls.mount, 1);
    CHECK(!registry.sourceFor("disabled"));
    const auto list = registry.listMounts();
    CHECK_EQ(list.size(), 2u);
    CHECK(list.size() == 2 && list[0].installed && list[0].mounted && list[0].installDir == installDir);
    CHECK(list.size() == 2 && list[1].installed && !list[1].mounted && list[1].installDir == temp.path);

    writeText(configFile, R"({"mounts":[{"id":"demo","enabled":false},]})");
    bool rejected = false;
    try {
        registry.loadConfig(configFile);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    CHECK(rejected);
    CHECK(registry.applyConfig().empty());
    CHECK(registry.sourceFor("demo"));
}

