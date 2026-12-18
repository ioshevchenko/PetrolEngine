#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core {

// A game mode is described by a mode.json manifest instead of being hardcoded in main.cpp.
// Required fields:
//   id, runtime identifier (for example "native" | "csharp"), profile, steam_app_id,
//   mounts, optional_mounts.
// Optional fields: assembly (C# entry assembly), assets (assets directory).
struct GameModeManifest {
    std::string id;
    std::string runtime;
    std::string profile;
    uint32_t steamAppId = 0;
    std::vector<std::string> mounts;
    std::vector<std::string> optionalMounts;
    std::string assembly;
    std::filesystem::path assetsDir;
    std::filesystem::path sourcePath;
    // Module-owned extension metadata keyed by module/extension id. Each value is the
    // raw JSON value fragment from the manifest (normally a JSON object).
    std::map<std::string, std::string> extensions;

    [[nodiscard]] std::optional<std::string_view> extensionJson(std::string_view key) const;
};

// Parses a mode.json document. Throws std::runtime_error on malformed JSON or missing fields.
GameModeManifest parseGameModeManifest(std::string_view json,
                                       std::string_view sourceName = "<memory>");

// Loads a manifest from disk. Relative `assembly` / `assets` paths are resolved against the
// manifest's directory. Throws std::runtime_error on I/O, parse, or validation errors.
GameModeManifest loadGameModeManifest(const std::filesystem::path& path);

// Default mode.json lookup (cwd and executable base dir, both `mode.json` and `config/mode.json`).
std::optional<GameModeManifest> findDefaultGameMode(const std::filesystem::path& workingDir,
                                                    const std::filesystem::path& basePath);

// Discovers valid manifests in the default locations and `modes/` / `config/modes/` dirs.
// Extra roots (typically initialized dynamic module directories) contribute `modes/*.json`
// and `mode.json`; local manifests keep precedence when ids collide.
std::vector<GameModeManifest> discoverGameModes(
        const std::filesystem::path& workingDir,
        const std::filesystem::path& basePath,
        const std::vector<std::filesystem::path>& extraModeRoots = {});

// Resolves an explicit `--mode` selector: an existing manifest path or a discovered mode id.
// Empty selector delegates to findDefaultGameMode(). Unknown explicit selectors throw.
std::optional<GameModeManifest> resolveGameMode(
        std::string_view selector,
        const std::filesystem::path& workingDir,
        const std::filesystem::path& basePath,
        const std::vector<std::filesystem::path>& extraModeRoots = {});

} // namespace core
