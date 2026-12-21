#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace core::package {

    // Canonical mount URI: mount://<mount_id>/<resource_path>.
    // The parser normalizes separators and rejects paths that could escape the
    // mount root (any ".." segment). It intentionally does not lowercase paths:
    // individual sources define their own case sensitivity and legacy Diesel
    // paths are hashed verbatim elsewhere.
    struct ResourceUri {
        std::string mountId;
        std::string path;

        [[nodiscard]] bool explicitMount() const noexcept { return !mountId.empty(); }
        [[nodiscard]] std::string toString() const;
    };

    enum class ResourceUriError {
        None,
        Empty,
        InvalidScheme,
        EmptyMount,
        EmptyPath,
        Traversal,
        InvalidCharacter,
    };

    struct ResourceUriParseResult {
        std::optional<ResourceUri> uri;
        ResourceUriError error = ResourceUriError::None;

        [[nodiscard]] bool ok() const noexcept {
            return uri.has_value() && error == ResourceUriError::None;
        }
    };

    [[nodiscard]] bool hasMountScheme(std::string_view input) noexcept;
    [[nodiscard]] ResourceUriParseResult parseResourceUri(std::string_view input);

    // Normalizes a local resource path (forward slashes, collapsed repeated
    // separators, leading separators removed, "." segments removed). Any ".."
    // segment is rejected so a mount URI can never address outside its root.
    [[nodiscard]] bool normalizeResourcePath(std::string_view input,
                                             std::string& output,
                                             ResourceUriError* error = nullptr);
    [[nodiscard]] std::string resourceUriString(std::string_view mountId,
                                                std::string_view path);

} // namespace core::package
