#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// Current schema version for petrol.module.json documents.
inline constexpr uint32_t kModuleManifestVersion = 1;
// Manifest API version expected by the dynamic module host.
inline constexpr uint32_t kModuleApiVersion = 1;

// Semantic version (MAJOR.MINOR.PATCH[-prerelease][+build]).
struct Version {
    uint32_t major = 0;
    uint32_t minor = 0;
    uint32_t patch = 0;
    std::string prerelease;
    std::string build;

    // Throws std::runtime_error on invalid SemVer text.
    static Version parse(std::string_view text);
    static std::optional<Version> tryParse(std::string_view text) noexcept;

    [[nodiscard]] std::string toString() const;

    // SemVer precedence comparison (-1, 0, 1). Build metadata is ignored.
    [[nodiscard]] int compare(const Version& other) const noexcept;

    [[nodiscard]] bool operator==(const Version& other) const noexcept { return compare(other) == 0; }
    [[nodiscard]] bool operator!=(const Version& other) const noexcept { return compare(other) != 0; }
    [[nodiscard]] bool operator<(const Version& other) const noexcept { return compare(other) < 0; }
    [[nodiscard]] bool operator<=(const Version& other) const noexcept { return compare(other) <= 0; }
    [[nodiscard]] bool operator>(const Version& other) const noexcept { return compare(other) > 0; }
    [[nodiscard]] bool operator>=(const Version& other) const noexcept { return compare(other) >= 0; }
};

// A single SemVer constraint: exact ("1.2.3" / "=1.2.3"), ">=", "<=", ">", "<",
// caret ("^1.2.3"), tilde ("~1.2.3") or wildcard ("*").
class VersionConstraint {
public:
    enum class Op {
        Exact,
        GreaterOrEqual,
        LessOrEqual,
        Greater,
        Less,
        Caret,
        Tilde,
        Any,
    };

    Op op = Op::Any;
    Version version;

    // Throws std::runtime_error on invalid constraint syntax.
    static VersionConstraint parse(std::string_view text);
    static std::optional<VersionConstraint> tryParse(std::string_view text) noexcept;

    [[nodiscard]] bool matches(const Version& candidate) const noexcept;
    [[nodiscard]] std::string toString() const;
};

struct ModuleDependency {
    std::string id;
    // Unset means any version is accepted.
    std::optional<VersionConstraint> constraint;
};

// Parsed petrol.module.json document.
// Required fields: manifestVersion, id, name, version, apiVersion.
// Optional fields: entry, platforms, depends, optionalDepends, provides, capabilities.
// A missing or empty `entry` denotes a managed/content-only module without a native
// C++ shared library (its directory can still ship mounts/, modes/ and other data).
// Unknown fields are ignored for forward compatibility.
struct ModuleManifest {
    uint32_t manifestVersion = 0;
    std::string id;
    std::string name;
    Version version;
    uint32_t apiVersion = 0;
    // Export symbol the host resolves when loading the module.
    std::string entry;
    // Empty means platform-independent. Exact platform id match otherwise.
    std::vector<std::string> platforms;
    std::vector<ModuleDependency> depends;
    std::vector<ModuleDependency> optionalDepends;
    std::vector<std::string> provides;
    std::vector<std::string> capabilities;
    std::filesystem::path sourcePath;

    [[nodiscard]] bool supportsPlatform(std::string_view platform) const noexcept;
};

// Parses a module manifest from JSON. Throws std::runtime_error with a clear message
// (prefixed with sourceName) on malformed JSON, unsupported schema version, or invalid fields.
ModuleManifest parseModuleManifest(std::string_view json, std::string_view sourceName = "<memory>");

// Loads a module manifest from disk. Throws std::runtime_error on I/O or parse errors.
ModuleManifest loadModuleManifest(const std::filesystem::path& path);

// API version compatibility helper. Modules must target the host's API version exactly.
[[nodiscard]] bool isApiVersionCompatible(uint32_t moduleApiVersion, uint32_t hostApiVersion) noexcept;

// Holds module manifests by id and resolves dependency load order. Does not load code.
class ModuleManifestRegistry {
public:
    // Throws std::runtime_error on empty or duplicate module id.
    void add(ModuleManifest manifest);

    [[nodiscard]] bool contains(std::string_view id) const;
    [[nodiscard]] const ModuleManifest* find(std::string_view id) const;

    // Deterministic (id-sorted) lookup helpers.
    [[nodiscard]] std::vector<const ModuleManifest*> findByCapability(std::string_view capability) const;
    [[nodiscard]] std::vector<const ModuleManifest*> findByProvide(std::string_view provide) const;
    [[nodiscard]] std::vector<std::string> ids() const;

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;

    // Platform filter: empty platform means no filtering. A non-empty platform excludes
    // manifests whose `platforms` list is non-empty and does not contain that platform.
    // Returns dependencies before their dependents with id-sorted tie-breaking.
    // Optional dependencies are ignored when absent; if present they must satisfy their
    // version constraint and are ordered before the dependent.
    // Throws std::runtime_error on missing required dependencies, unsatisfied version
    // constraints, or dependency cycles.
    [[nodiscard]] std::vector<const ModuleManifest*> resolveLoadOrder(
            std::string_view platform = {}) const;

    // Verifies all active modules match hostApiVersion, then resolves load order.
    // Throws std::runtime_error on API version mismatch or resolution errors.
    [[nodiscard]] std::vector<const ModuleManifest*> resolveLoadOrderForApi(
            uint32_t hostApiVersion, std::string_view platform = {}) const;

private:
    std::map<std::string, ModuleManifest> m_modules;
};

} // namespace core
