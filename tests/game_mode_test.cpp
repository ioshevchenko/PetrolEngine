#include "test_main.hpp"

#include "engine/GameMode.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

struct TempModeDir {
    std::filesystem::path path;

    TempModeDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("petrol_mode_test_" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }

    ~TempModeDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    void write(const std::filesystem::path& relative, const std::string& text) const {
        const auto file = path / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out << text;
    }
};

bool throwsRuntimeError(auto&& fn) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

constexpr const char* kSampleMode = R"({
  "id": "sample_mode",
  "runtime": "native",
  "profile": "sample",
  "steam_app_id": 218620,
  "mounts": ["sample", "base_mod_overrides"],
  "optional_mounts": ["alt_mode", "alt_b"],
  "assets": "assets_dir",
  "assembly": "game/Petrol.TestMode.dll",
  "future_field": {"ignored": [true, null, 1.5]}
})";

} // namespace

TEST_CASE(game_mode_manifest_parses_required_and_optional_fields) {
    const auto mode = core::parseGameModeManifest(kSampleMode);
    CHECK_EQ(mode.id, std::string("sample_mode"));
    CHECK_EQ(mode.runtime, std::string("native"));
    CHECK_EQ(mode.profile, std::string("sample"));
    CHECK_EQ(mode.steamAppId, uint32_t(218620));
    CHECK_EQ(mode.mounts.size(), size_t(2));
    if (mode.mounts.size() == 2) {
        CHECK_EQ(mode.mounts[0], std::string("sample"));
        CHECK_EQ(mode.mounts[1], std::string("base_mod_overrides"));
    }
    CHECK_EQ(mode.optionalMounts.size(), size_t(2));
    if (mode.optionalMounts.size() == 2) {
        CHECK_EQ(mode.optionalMounts[0], std::string("alt_mode"));
        CHECK_EQ(mode.optionalMounts[1], std::string("alt_b"));
    }
    CHECK_EQ(mode.assembly, std::string("game/Petrol.TestMode.dll"));
    CHECK_EQ(mode.assetsDir, std::filesystem::path("assets_dir"));
}

TEST_CASE(game_mode_manifest_requires_id_runtime_and_profile) {
    CHECK(throwsRuntimeError([] { core::parseGameModeManifest(R"({"runtime":"native","profile":"sample"})"); }));
    CHECK(throwsRuntimeError([] { core::parseGameModeManifest(R"({"id":"x","profile":"sample"})"); }));
    CHECK(throwsRuntimeError([] { core::parseGameModeManifest(R"({"id":"x","runtime":"native"})"); }));
    CHECK(throwsRuntimeError([] { core::parseGameModeManifest(R"({"id":"x",)"); }));
    CHECK(throwsRuntimeError([] { core::parseGameModeManifest(R"({"id":"x","runtime":"native","profile":"sample","steam_app_id":-1})"); }));
}

TEST_CASE(game_mode_manifest_rejects_required_optional_mount_overlap) {
    CHECK(throwsRuntimeError([] {
        core::parseGameModeManifest(
            R"({"id":"x","runtime":"native","profile":"sample","mounts":["sample"],"optional_mounts":["sample"]})");
    }));
}

TEST_CASE(game_mode_manifest_parses_extensions_as_raw_json_fragments) {
    const auto mode = core::parseGameModeManifest(R"({
      "id": "x",
      "runtime": "native",
      "profile": "sample",
      "extensions": {
        "steam": {"app_id": 218620},
        "nested": {"flags":[true,false,null],"num":1.5,"obj":{"k":"v"}},
        "plain": "text"
      }
    })");
    CHECK_EQ(mode.extensions.size(), size_t(3));
    const auto steam = mode.extensions.find("steam");
    CHECK(steam != mode.extensions.end());
    if (steam != mode.extensions.end())
        CHECK_EQ(steam->second, std::string("{\"app_id\": 218620}"));
    const auto nested = mode.extensionJson("nested");
    CHECK(nested.has_value());
    if (nested)
        CHECK_EQ(*nested, std::string_view(R"({"flags":[true,false,null],"num":1.5,"obj":{"k":"v"}})"));
    CHECK_EQ(mode.extensionJson("plain").value_or(std::string_view{}), std::string_view("\"text\""));
    CHECK(!mode.extensionJson("missing").has_value());

    const auto empty = core::parseGameModeManifest(
        R"({"id":"x","runtime":"native","profile":"sample","extensions":{}})");
    CHECK(empty.extensions.empty());
}

TEST_CASE(game_mode_manifest_rejects_non_object_extensions) {
    CHECK(throwsRuntimeError([] {
        core::parseGameModeManifest(
            R"({"id":"x","runtime":"native","profile":"sample","extensions":[]})");
    }));
    CHECK(throwsRuntimeError([] {
        core::parseGameModeManifest(
            R"({"id":"x","runtime":"native","profile":"sample","extensions":"oops"})");
    }));
    CHECK(throwsRuntimeError([] {
        core::parseGameModeManifest(
            R"({"id":"x","runtime":"native","profile":"sample","extensions":42})");
    }));
    CHECK(throwsRuntimeError([] {
        core::parseGameModeManifest(
            R"({"id":"x","runtime":"native","profile":"sample","extensions":{"broken":}})");
    }));
}

TEST_CASE(game_mode_discovery_includes_module_roots_and_prefers_local_manifests) {
    TempModeDir local;
    TempModeDir module;
    module.write("mode.json", R"({
      "id": "rootmode",
      "runtime": "native",
      "profile": "module-root",
      "mounts": [],
      "optional_mounts": []
    })");
    module.write("modes/sample.json", R"({
      "id": "sample",
      "runtime": "native",
      "profile": "module-sample",
      "mounts": ["sample_mount"],
      "optional_mounts": [],
      "extensions": {"sample_ext": {"value": 7}}
    })");
    module.write("modes/other.json", R"({
      "id": "other",
      "runtime": "native",
      "profile": "module-other",
      "mounts": [],
      "optional_mounts": []
    })");
    module.write("modes/broken.json", "{ not json");

    const std::vector<std::filesystem::path> extraRoots{module.path, module.path};
    const auto moduleModes = core::discoverGameModes(local.path, {}, extraRoots);
    CHECK_EQ(moduleModes.size(), size_t(3));
    if (moduleModes.size() == 3) {
        CHECK_EQ(moduleModes[0].id, std::string("other"));
        CHECK_EQ(moduleModes[1].id, std::string("rootmode"));
        CHECK_EQ(moduleModes[2].id, std::string("sample"));
        CHECK_EQ(moduleModes[2].profile, std::string("module-sample"));
        CHECK_EQ(moduleModes[2].sourcePath.filename(), std::filesystem::path("sample.json"));
        const auto ext = moduleModes[2].extensionJson("sample_ext");
        CHECK(ext.has_value());
        if (ext) CHECK_EQ(*ext, std::string_view(R"({"value": 7})"));
    }

    const auto resolvedSample = core::resolveGameMode("sample", local.path, {}, extraRoots);
    CHECK(resolvedSample.has_value());
    if (resolvedSample) {
        CHECK_EQ(resolvedSample->profile, std::string("module-sample"));
        CHECK_EQ(resolvedSample->extensions.size(), size_t(1));
    }

    local.write("mode.json", R"({
      "id": "rootmode",
      "runtime": "csharp",
      "profile": "local-root",
      "mounts": [],
      "optional_mounts": []
    })");
    local.write("modes/sample.json", R"({
      "id": "sample",
      "runtime": "csharp",
      "profile": "local-sample",
      "mounts": [],
      "optional_mounts": []
    })");

    const auto resolvedRoot = core::resolveGameMode("rootmode", local.path, {}, extraRoots);
    CHECK(resolvedRoot.has_value());
    if (resolvedRoot) {
        CHECK_EQ(resolvedRoot->profile, std::string("local-root"));
        CHECK_EQ(resolvedRoot->sourcePath, local.path / "mode.json");
    }
    const auto resolvedLocal = core::resolveGameMode("sample", local.path, {}, extraRoots);
    CHECK(resolvedLocal.has_value());
    if (resolvedLocal) {
        CHECK_EQ(resolvedLocal->profile, std::string("local-sample"));
        CHECK_EQ(resolvedLocal->sourcePath, local.path / "modes" / "sample.json");
    }

    const auto overridden = core::discoverGameModes(local.path, {}, extraRoots);
    CHECK_EQ(overridden.size(), size_t(3));
    if (overridden.size() == 3) {
        CHECK_EQ(overridden[0].id, std::string("other"));
        CHECK_EQ(overridden[1].id, std::string("rootmode"));
        CHECK_EQ(overridden[1].profile, std::string("local-root"));
        CHECK_EQ(overridden[2].id, std::string("sample"));
        CHECK_EQ(overridden[2].profile, std::string("local-sample"));
    }
}

TEST_CASE(game_mode_manifest_discovery_and_resolution) {
    TempModeDir temp;
    temp.write("mode.json", kSampleMode);
    temp.write("config/modes/alt_mode.json", R"({
      "id": "alt_mode",
      "runtime": "native",
      "profile": "alt_mode",
      "steam_app_id": 24240,
      "mounts": ["alt_mode"],
      "optional_mounts": []
    })");
    temp.write("config/modes/broken.json", "{ not json");

    const auto defaultMode = core::findDefaultGameMode(temp.path, {});
    CHECK(defaultMode.has_value());
    if (defaultMode) {
        CHECK_EQ(defaultMode->id, std::string("sample_mode"));
        CHECK_EQ(defaultMode->sourcePath.filename(), std::filesystem::path("mode.json"));
        CHECK_EQ(defaultMode->assetsDir, temp.path / "assets_dir");
    }

    const auto byId = core::resolveGameMode("alt_mode", temp.path, {});
    CHECK(byId.has_value());
    if (byId) {
        CHECK_EQ(byId->profile, std::string("alt_mode"));
        CHECK_EQ(byId->steamAppId, uint32_t(24240));
    }

    const auto byPath = core::resolveGameMode("config/modes/alt_mode.json", temp.path, {});
    CHECK(byPath.has_value());
    if (byPath) CHECK_EQ(byPath->id, std::string("alt_mode"));

    const auto discovered = core::discoverGameModes(temp.path, {});
    CHECK_EQ(discovered.size(), size_t(2));
    if (discovered.size() == 2) {
        CHECK_EQ(discovered[0].id, std::string("alt_mode"));
        CHECK_EQ(discovered[1].id, std::string("sample_mode"));
    }

    CHECK(throwsRuntimeError([&] { core::resolveGameMode("missing", temp.path, {}); }));
}

TEST_CASE(game_mode_missing_manifest_returns_empty_default) {
    TempModeDir temp;
    CHECK(!core::findDefaultGameMode(temp.path, {}).has_value());
    CHECK(!core::resolveGameMode("", temp.path, {}).has_value());
    CHECK(core::discoverGameModes(temp.path, {}).empty());
}
