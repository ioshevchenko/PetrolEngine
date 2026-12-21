#include "test_main.hpp"

#include "engine/ModuleManifest.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

bool throwsRuntime(auto&& fn) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool throwsRuntimeMentioning(auto&& fn, std::string_view needle) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find(needle) != std::string_view::npos;
    }
    return false;
}

core::ModuleManifest makeManifest(std::string id, std::string version) {
    core::ModuleManifest manifest;
    manifest.manifestVersion = core::kModuleManifestVersion;
    manifest.id = id;
    manifest.name = id;
    manifest.version = core::Version::parse(version);
    manifest.apiVersion = 1;
    manifest.entry = "PetrolModule_Entry_" + id;
    return manifest;
}

core::ModuleDependency dep(std::string id, std::string constraint = {}) {
    core::ModuleDependency dependency;
    dependency.id = std::move(id);
    if (!constraint.empty())
        dependency.constraint = core::VersionConstraint::parse(constraint);
    return dependency;
}

struct TempModuleDir {
    std::filesystem::path path;

    TempModuleDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("petrol_module_manifest_test_" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }

    ~TempModuleDir() {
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

} // namespace

TEST_CASE(module_manifest_parses_full_schema) {
    constexpr const char* kJson = R"({
      "manifestVersion": 1,
      "id": "example.renderer",
      "name": "Example Renderer",
      "version": "1.2.3-beta.1+abc",
      "apiVersion": 2,
      "entry": "PetrolModule_RendererEntry",
      "platforms": ["windows", "linux"],
      "depends": [
        {"id": "core.base", "version": "^1.0.0"},
        {"id": "core.util"}
      ],
      "optionalDepends": [
        {"id": "extra.audio", "version": "~1.4.0"}
      ],
      "provides": ["renderer"],
      "capabilities": ["scene.load", "audio.mix"],
      "futureField": {"ignored": [true, false, null, 1.5]}
    })";

    const auto manifest = core::parseModuleManifest(kJson);
    CHECK_EQ(manifest.manifestVersion, core::kModuleManifestVersion);
    CHECK_EQ(manifest.id, std::string("example.renderer"));
    CHECK_EQ(manifest.name, std::string("Example Renderer"));
    CHECK_EQ(manifest.version.major, uint32_t(1));
    CHECK_EQ(manifest.version.minor, uint32_t(2));
    CHECK_EQ(manifest.version.patch, uint32_t(3));
    CHECK_EQ(manifest.version.prerelease, std::string("beta.1"));
    CHECK_EQ(manifest.version.build, std::string("abc"));
    CHECK_EQ(manifest.version.toString(), std::string("1.2.3-beta.1+abc"));
    CHECK_EQ(manifest.apiVersion, uint32_t(2));
    CHECK_EQ(manifest.entry, std::string("PetrolModule_RendererEntry"));
    CHECK_EQ(manifest.platforms.size(), size_t(2));
    CHECK(manifest.supportsPlatform("windows"));
    CHECK(manifest.supportsPlatform("linux"));
    CHECK(!manifest.supportsPlatform("macos"));
    CHECK_EQ(manifest.depends.size(), size_t(2));
    if (manifest.depends.size() == 2) {
        CHECK_EQ(manifest.depends[0].id, std::string("core.base"));
        CHECK(manifest.depends[0].constraint.has_value());
        if (manifest.depends[0].constraint)
            CHECK_EQ(manifest.depends[0].constraint->toString(), std::string("^1.0.0"));
        CHECK_EQ(manifest.depends[1].id, std::string("core.util"));
        CHECK(!manifest.depends[1].constraint.has_value());
    }
    CHECK_EQ(manifest.optionalDepends.size(), size_t(1));
    if (manifest.optionalDepends.size() == 1) {
        CHECK_EQ(manifest.optionalDepends[0].id, std::string("extra.audio"));
        CHECK(manifest.optionalDepends[0].constraint.has_value());
        if (manifest.optionalDepends[0].constraint)
            CHECK_EQ(manifest.optionalDepends[0].constraint->toString(), std::string("~1.4.0"));
    }
    CHECK_EQ(manifest.provides.size(), size_t(1));
    if (manifest.provides.size() == 1) CHECK_EQ(manifest.provides[0], std::string("renderer"));
    CHECK_EQ(manifest.capabilities.size(), size_t(2));
    if (manifest.capabilities.size() == 2) {
        CHECK_EQ(manifest.capabilities[0], std::string("scene.load"));
        CHECK_EQ(manifest.capabilities[1], std::string("audio.mix"));
    }
}

TEST_CASE(module_manifest_parses_minimal_fields_and_defaults) {
    const auto manifest = core::parseModuleManifest(R"({
      "manifestVersion": 1,
      "id": "minimal",
      "name": "Minimal",
      "version": "0.1.0",
      "apiVersion": 1,
      "entry": "MinimalEntry"
    })");
    CHECK_EQ(manifest.id, std::string("minimal"));
    CHECK_EQ(manifest.entry, std::string("MinimalEntry"));
    CHECK(manifest.platforms.empty());
    CHECK(manifest.supportsPlatform("windows"));
    CHECK(manifest.supportsPlatform("linux"));
    CHECK(manifest.depends.empty());
    CHECK(manifest.optionalDepends.empty());
    CHECK(manifest.provides.empty());
    CHECK(manifest.capabilities.empty());
}

TEST_CASE(module_manifest_allows_missing_or_empty_entry_for_managed_modules) {
    const auto missing = core::parseModuleManifest(R"({
      "manifestVersion": 1,
      "id": "managed.content",
      "name": "Managed Content",
      "version": "1.0.0",
      "apiVersion": 1,
      "optionalDepends": [{"id": "steam"}]
    })");
    CHECK(missing.entry.empty());
    CHECK_EQ(missing.optionalDepends.size(), size_t(1));
    if (missing.optionalDepends.size() == 1)
        CHECK_EQ(missing.optionalDepends[0].id, std::string("steam"));

    const auto empty = core::parseModuleManifest(R"({
      "manifestVersion": 1,
      "id": "managed.empty",
      "name": "Managed Empty Entry",
      "version": "1.0.0",
      "apiVersion": 1,
      "entry": ""
    })");
    CHECK(empty.entry.empty());
}

TEST_CASE(module_manifest_validation_errors) {
    CHECK(throwsRuntimeMentioning([] { core::parseModuleManifest(""); }, "JSON"));
    CHECK(throwsRuntimeMentioning([] { core::parseModuleManifest("{ not json"); }, "JSON"));
    CHECK(throwsRuntimeMentioning([] { core::parseModuleManifest("[]"); }, "JSON"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e"})");
    }, "manifestVersion"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":2,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e"})");
    }, "unsupported manifestVersion"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"name":"A","version":"1.0.0","apiVersion":1,"entry":"e"})");
    }, "id"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","version":"1.0.0","apiVersion":1,"entry":"e"})");
    }, "name"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","apiVersion":1,"entry":"e"})");
    }, "version"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","entry":"e"})");
    }, "apiVersion"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"bad symbol"})");
    }, "entry"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.2","apiVersion":1,"entry":"e"})");
    }, "version"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":-1,"entry":"e"})");
    }, "non-negative"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":5,"name":"A","version":"1.0.0","apiVersion":1,"entry":"e"})");
    }, "JSON"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e",
          "depends":[{"id":"dep","version":">="}]})");
    }, "constraint"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e",
          "depends":[{"id":"dep"},{"id":"dep"}]})");
    }, "duplicate dependency"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e",
          "depends":[{"version":"1.0.0"}]})");
    }, "depends"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e",
          "capabilities":[""]})");
    }, "capabilities"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e",
          "depends":[{"id":"dep"}],"optionalDepends":[{"id":"dep"}]})");
    }, "both depends and optionalDepends"));
    CHECK(throwsRuntimeMentioning([] {
        core::parseModuleManifest(R"({"manifestVersion":1,"id":"a","name":"A","version":"1.0.0","apiVersion":1,"entry":"e"} trailing)");
    }, "trailing"));
}

TEST_CASE(module_version_parse_and_ordering) {
    const auto version = core::Version::parse("1.2.3-rc.1+build.5");
    CHECK_EQ(version.toString(), std::string("1.2.3-rc.1+build.5"));
    CHECK_EQ(version.major, uint32_t(1));
    CHECK_EQ(version.minor, uint32_t(2));
    CHECK_EQ(version.patch, uint32_t(3));
    CHECK_EQ(version.prerelease, std::string("rc.1"));
    CHECK_EQ(version.build, std::string("build.5"));

    const auto plain = core::Version::parse("1.2.3");
    CHECK_EQ(plain.toString(), std::string("1.2.3"));

    const std::vector<std::string> ordered = {
        "1.0.0-alpha",
        "1.0.0-alpha.1",
        "1.0.0-alpha.beta",
        "1.0.0-beta",
        "1.0.0-beta.2",
        "1.0.0-beta.11",
        "1.0.0-rc.1",
        "1.0.0",
        "1.0.1",
        "1.1.0",
        "2.0.0",
    };
    for (size_t i = 0; i + 1 < ordered.size(); ++i) {
        const auto left = core::Version::parse(ordered[i]);
        const auto right = core::Version::parse(ordered[i + 1]);
        CHECK(left < right);
        CHECK(right > left);
        CHECK_EQ(left.compare(right), -1);
        CHECK_EQ(right.compare(left), 1);
    }

    CHECK(core::Version::parse("1.0.0+one") == core::Version::parse("1.0.0+two"));
    CHECK_EQ(core::Version::parse("1.0.0+one").compare(core::Version::parse("1.0.0+two")), 0);
    CHECK(core::Version::parse("1.0.0-alpha+one") == core::Version::parse("1.0.0-alpha+two"));

    for (const char* invalid : {"", "1", "1.2", "01.2.3", "1.02.3", "1.2.03", "1.2.3-",
                                "1.2.3-01", "1.2.3+", "1.2.3+a_b", "1.2.3+a..b",
                                "v1.2.3", "1.2.3.4", "1.2.x", "1.2.3 extra"}) {
        CHECK(!core::Version::tryParse(invalid).has_value());
        CHECK(throwsRuntime([&] { core::Version::parse(invalid); }));
    }
}

TEST_CASE(module_version_constraints_match) {
    const auto v123 = core::Version::parse("1.2.3");
    const auto v124 = core::Version::parse("1.2.4");
    const auto v130 = core::Version::parse("1.3.0");
    const auto v200 = core::Version::parse("2.0.0");

    CHECK(core::VersionConstraint::parse("1.2.3").matches(v123));
    CHECK(!core::VersionConstraint::parse("1.2.3").matches(v124));
    CHECK(core::VersionConstraint::parse("=1.2.3").matches(v123));
    CHECK(!core::VersionConstraint::parse("=1.2.3").matches(v124));
    CHECK(core::VersionConstraint::parse(">=1.2.3").matches(v123));
    CHECK(core::VersionConstraint::parse(">=1.2.3").matches(v200));
    CHECK(!core::VersionConstraint::parse(">=1.2.3").matches(core::Version::parse("1.2.2")));
    CHECK(core::VersionConstraint::parse("<=1.2.3").matches(v123));
    CHECK(!core::VersionConstraint::parse("<=1.2.3").matches(v124));
    CHECK(core::VersionConstraint::parse(">1.2.3").matches(v124));
    CHECK(!core::VersionConstraint::parse(">1.2.3").matches(v123));
    CHECK(core::VersionConstraint::parse("<1.2.3").matches(core::Version::parse("1.2.2")));
    CHECK(!core::VersionConstraint::parse("<1.2.3").matches(v123));
    CHECK(core::VersionConstraint::parse("*").matches(v123));
    CHECK(core::VersionConstraint::parse("*").matches(core::Version::parse("0.0.0-dev")));

    CHECK(core::VersionConstraint::parse("^1.2.3").matches(v123));
    CHECK(core::VersionConstraint::parse("^1.2.3").matches(v130));
    CHECK(!core::VersionConstraint::parse("^1.2.3").matches(core::Version::parse("1.2.2")));
    CHECK(!core::VersionConstraint::parse("^1.2.3").matches(v200));
    CHECK(core::VersionConstraint::parse("^0.2.3").matches(core::Version::parse("0.2.9")));
    CHECK(!core::VersionConstraint::parse("^0.2.3").matches(core::Version::parse("0.3.0")));
    CHECK(core::VersionConstraint::parse("^0.0.3").matches(core::Version::parse("0.0.3")));
    CHECK(!core::VersionConstraint::parse("^0.0.3").matches(core::Version::parse("0.0.4")));

    CHECK(core::VersionConstraint::parse("~1.2.3").matches(v123));
    CHECK(core::VersionConstraint::parse("~1.2.3").matches(core::Version::parse("1.2.9")));
    CHECK(!core::VersionConstraint::parse("~1.2.3").matches(v130));
    CHECK(!core::VersionConstraint::parse("~1.2.3").matches(core::Version::parse("1.2.2")));

    CHECK_EQ(core::VersionConstraint::parse("  >= 1.2.3 ").toString(), std::string(">=1.2.3"));
    CHECK_EQ(core::VersionConstraint::parse("1.2.3").toString(), std::string("=1.2.3"));
    CHECK_EQ(core::VersionConstraint::parse("*").toString(), std::string("*"));

    for (const char* invalid : {"", "   ", ">=", "^", "~", "abc", ">=*", ">=", "1.2", "~1"}) {
        CHECK(!core::VersionConstraint::tryParse(invalid).has_value());
        CHECK(throwsRuntime([&] { core::VersionConstraint::parse(invalid); }));
    }
}

TEST_CASE(module_registry_add_and_lookup) {
    core::ModuleManifestRegistry registry;
    CHECK(registry.empty());
    CHECK_EQ(registry.size(), size_t(0));

    auto a = makeManifest("alpha", "1.0.0");
    a.capabilities = {"audio.mix", "scene.load"};
    a.provides = {"renderer"};
    auto b = makeManifest("beta", "1.0.0");
    b.capabilities = {"audio.mix"};
    registry.add(a);
    registry.add(b);

    CHECK(!registry.empty());
    CHECK_EQ(registry.size(), size_t(2));
    CHECK(registry.contains("alpha"));
    CHECK(!registry.contains("missing"));
    CHECK(registry.find("alpha") != nullptr);
    CHECK(registry.find("missing") == nullptr);
    if (const auto* found = registry.find("alpha")) {
        CHECK_EQ(found->version.toString(), std::string("1.0.0"));
    }

    const auto ids = registry.ids();
    CHECK_EQ(ids.size(), size_t(2));
    if (ids.size() == 2) {
        CHECK_EQ(ids[0], std::string("alpha"));
        CHECK_EQ(ids[1], std::string("beta"));
    }

    const auto audio = registry.findByCapability("audio.mix");
    CHECK_EQ(audio.size(), size_t(2));
    if (audio.size() == 2) {
        CHECK_EQ(audio[0]->id, std::string("alpha"));
        CHECK_EQ(audio[1]->id, std::string("beta"));
    }
    const auto scene = registry.findByCapability("scene.load");
    CHECK_EQ(scene.size(), size_t(1));
    if (scene.size() == 1) CHECK_EQ(scene[0]->id, std::string("alpha"));
    CHECK(registry.findByCapability("missing").empty());

    const auto renderer = registry.findByProvide("renderer");
    CHECK_EQ(renderer.size(), size_t(1));
    if (renderer.size() == 1) CHECK_EQ(renderer[0]->id, std::string("alpha"));
    CHECK(registry.findByProvide("missing").empty());

    CHECK(throwsRuntimeMentioning([&] { registry.add(makeManifest("alpha", "2.0.0")); }, "duplicate"));
    CHECK(throwsRuntimeMentioning([&] { registry.add(makeManifest("", "1.0.0")); }, "empty"));
}

TEST_CASE(module_registry_resolves_topological_order) {
    core::ModuleManifestRegistry registry;
    registry.add(makeManifest("d", "1.0.0"));
    auto c = makeManifest("c", "1.0.0");
    c.depends = {dep("b", "^1.0.0")};
    registry.add(c);
    auto b = makeManifest("b", "1.0.0");
    b.depends = {dep("a")};
    registry.add(b);
    registry.add(makeManifest("a", "1.0.0"));

    const auto order = registry.resolveLoadOrder();
    CHECK_EQ(order.size(), size_t(4));
    if (order.size() == 4) {
        CHECK_EQ(order[0]->id, std::string("a"));
        CHECK_EQ(order[1]->id, std::string("b"));
        CHECK_EQ(order[2]->id, std::string("c"));
        CHECK_EQ(order[3]->id, std::string("d"));
    }

    core::ModuleManifestRegistry branch;
    auto x = makeManifest("x", "1.0.0");
    x.depends = {dep("z")};
    auto y = makeManifest("y", "1.0.0");
    y.depends = {dep("z")};
    branch.add(x);
    branch.add(y);
    branch.add(makeManifest("z", "1.0.0"));
    const auto branchOrder = branch.resolveLoadOrder();
    CHECK_EQ(branchOrder.size(), size_t(3));
    if (branchOrder.size() == 3) {
        CHECK_EQ(branchOrder[0]->id, std::string("z"));
        CHECK_EQ(branchOrder[1]->id, std::string("x"));
        CHECK_EQ(branchOrder[2]->id, std::string("y"));
    }
}

TEST_CASE(module_registry_handles_optional_dependencies) {
    core::ModuleManifestRegistry registry;
    auto app = makeManifest("app", "1.0.0");
    app.optionalDepends = {dep("missing", ">=1.0.0")};
    registry.add(app);
    auto order = registry.resolveLoadOrder();
    CHECK_EQ(order.size(), size_t(1));
    if (order.size() == 1) CHECK_EQ(order[0]->id, std::string("app"));

    core::ModuleManifestRegistry withOptional;
    auto app2 = makeManifest("app", "1.0.0");
    app2.optionalDepends = {dep("plugin", "^2.0.0")};
    withOptional.add(app2);
    withOptional.add(makeManifest("plugin", "2.1.0"));
    order = withOptional.resolveLoadOrder();
    CHECK_EQ(order.size(), size_t(2));
    if (order.size() == 2) {
        CHECK_EQ(order[0]->id, std::string("plugin"));
        CHECK_EQ(order[1]->id, std::string("app"));
    }

    core::ModuleManifestRegistry incompatibleOptional;
    auto app3 = makeManifest("app", "1.0.0");
    app3.optionalDepends = {dep("plugin", "^2.0.0")};
    incompatibleOptional.add(app3);
    incompatibleOptional.add(makeManifest("plugin", "3.0.0"));
    CHECK(throwsRuntimeMentioning([&] { (void)incompatibleOptional.resolveLoadOrder(); }, "optionally depends on"));
}

TEST_CASE(module_registry_reports_dependency_errors) {
    core::ModuleManifestRegistry missing;
    auto app = makeManifest("app", "1.0.0");
    app.depends = {dep("missing", ">=1.0.0")};
    missing.add(app);
    CHECK(throwsRuntimeMentioning([&] { (void)missing.resolveLoadOrder(); }, "not registered"));
    CHECK(throwsRuntimeMentioning([&] { (void)missing.resolveLoadOrder(); }, "missing"));

    core::ModuleManifestRegistry versionMismatch;
    auto app2 = makeManifest("app", "1.0.0");
    app2.depends = {dep("base", ">=2.0.0")};
    versionMismatch.add(app2);
    versionMismatch.add(makeManifest("base", "1.0.0"));
    CHECK(throwsRuntimeMentioning([&] { (void)versionMismatch.resolveLoadOrder(); }, ">=2.0.0"));

    core::ModuleManifestRegistry cycle;
    auto a = makeManifest("a", "1.0.0");
    a.depends = {dep("b")};
    auto b = makeManifest("b", "1.0.0");
    b.depends = {dep("a")};
    cycle.add(a);
    cycle.add(b);
    CHECK(throwsRuntimeMentioning([&] { (void)cycle.resolveLoadOrder(); }, "cycle"));

    core::ModuleManifestRegistry selfCycle;
    auto self = makeManifest("self", "1.0.0");
    self.depends = {dep("self")};
    selfCycle.add(self);
    CHECK(throwsRuntimeMentioning([&] { (void)selfCycle.resolveLoadOrder(); }, "cycle"));
}

TEST_CASE(module_registry_filters_platforms) {
    core::ModuleManifestRegistry registry;
    registry.add(makeManifest("common", "1.0.0"));
    auto windows = makeManifest("win", "1.0.0");
    windows.platforms = {"windows"};
    registry.add(windows);
    auto linuxManifest = makeManifest("nix", "1.0.0");
    linuxManifest.platforms = {"linux"};
    registry.add(linuxManifest);
    auto winOnly = makeManifest("winOnly", "1.0.0");
    winOnly.platforms = {"windows"};
    winOnly.depends = {dep("win")};
    registry.add(winOnly);
    auto nixOptional = makeManifest("nixOpt", "1.0.0");
    nixOptional.optionalDepends = {dep("nix")};
    registry.add(nixOptional);

    const auto windowsOrder = registry.resolveLoadOrder("windows");
    CHECK_EQ(windowsOrder.size(), size_t(4));
    bool sawWin = false;
    bool sawNix = false;
    bool winBeforeWinOnly = false;
    for (size_t i = 0; i < windowsOrder.size(); ++i) {
        if (windowsOrder[i]->id == "win") sawWin = true;
        if (windowsOrder[i]->id == "nix") sawNix = true;
        if (windowsOrder[i]->id == "winOnly" && sawWin) winBeforeWinOnly = true;
    }
    CHECK(sawWin);
    CHECK(!sawNix);
    CHECK(winBeforeWinOnly);

    const auto nixOrder = registry.resolveLoadOrder("linux");
    CHECK_EQ(nixOrder.size(), size_t(3));
    bool nixBeforeOptional = false;
    bool sawNixLinux = false;
    for (size_t i = 0; i < nixOrder.size(); ++i) {
        if (nixOrder[i]->id == "nix") sawNixLinux = true;
        if (nixOrder[i]->id == "nixOpt" && sawNixLinux) nixBeforeOptional = true;
    }
    CHECK(sawNixLinux);
    CHECK(nixBeforeOptional);
    for (const auto* manifest : nixOrder) {
        CHECK(manifest->id != "win");
        CHECK(manifest->id != "winOnly");
    }

    const auto plan9Order = registry.resolveLoadOrder("plan9");
    CHECK_EQ(plan9Order.size(), size_t(2)); // common + nixOpt (optional nix absent)
    for (const auto* manifest : plan9Order) {
        CHECK(manifest->id != "win");
        CHECK(manifest->id != "nix");
        CHECK(manifest->id != "winOnly");
    }

    core::ModuleManifestRegistry platformRequired;
    auto app = makeManifest("app", "1.0.0");
    app.depends = {dep("win")};
    platformRequired.add(app);
    auto win = makeManifest("win", "1.0.0");
    win.platforms = {"windows"};
    platformRequired.add(win);
    CHECK(throwsRuntimeMentioning([&] { (void)platformRequired.resolveLoadOrder("linux"); }, "platform"));
    CHECK(throwsRuntimeMentioning([&] { (void)platformRequired.resolveLoadOrder("linux"); }, "win"));
}

TEST_CASE(module_registry_checks_api_version) {
    CHECK(core::isApiVersionCompatible(1, 1));
    CHECK(!core::isApiVersionCompatible(1, 2));
    CHECK(!core::isApiVersionCompatible(2, 1));

    core::ModuleManifestRegistry registry;
    auto current = makeManifest("current", "1.0.0");
    current.apiVersion = 2;
    registry.add(current);
    auto legacy = makeManifest("legacy", "1.0.0");
    legacy.apiVersion = 1;
    legacy.platforms = {"old-platform"};
    registry.add(legacy);

    const auto order = registry.resolveLoadOrderForApi(2, "windows");
    CHECK_EQ(order.size(), size_t(1));
    if (order.size() == 1) CHECK_EQ(order[0]->id, std::string("current"));
    CHECK(throwsRuntimeMentioning([&] { (void)registry.resolveLoadOrderForApi(1, "windows"); }, "apiVersion"));
    CHECK(throwsRuntimeMentioning([&] { (void)registry.resolveLoadOrderForApi(2); }, "apiVersion"));
}

TEST_CASE(module_manifest_loads_from_file) {
    TempModuleDir temp;
    temp.write("petrol.module.json", R"({
      "manifestVersion": 1,
      "id": "disk.module",
      "name": "Disk Module",
      "version": "3.4.5",
      "apiVersion": 1,
      "entry": "DiskEntry"
    })");

    const auto path = temp.path / "petrol.module.json";
    const auto manifest = core::loadModuleManifest(path);
    CHECK_EQ(manifest.id, std::string("disk.module"));
    CHECK_EQ(manifest.sourcePath, path);
    CHECK_EQ(manifest.version.toString(), std::string("3.4.5"));

    temp.write("broken.module.json", "{ broken");
    CHECK(throwsRuntimeMentioning([&] { core::loadModuleManifest(temp.path / "broken.module.json"); }, "broken.module.json"));
    CHECK(throwsRuntimeMentioning([&] { core::loadModuleManifest(temp.path / "missing.module.json"); }, "could not open"));
}
