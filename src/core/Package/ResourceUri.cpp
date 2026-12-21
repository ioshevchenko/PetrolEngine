#include "ResourceUri.hpp"

namespace core::package {
    namespace {
        constexpr std::string_view kMountScheme = "mount://";

        bool validMountId(std::string_view id) {
            if (id.empty() || id == "." || id == "..") return false;
            for (const unsigned char ch : id) {
                if (ch == '/' || ch == '\\' || ch == '\0' || ch < 0x20) return false;
            }
            return true;
        }
    }

    bool hasMountScheme(std::string_view input) noexcept {
        return input.size() >= kMountScheme.size() &&
               input.compare(0, kMountScheme.size(), kMountScheme) == 0;
    }

    std::string resourceUriString(std::string_view mountId, std::string_view path) {
        std::string result;
        result.reserve(kMountScheme.size() + mountId.size() + 1 + path.size());
        result.append(kMountScheme);
        result.append(mountId);
        result.push_back('/');
        result.append(path);
        return result;
    }

    bool normalizeResourcePath(std::string_view input, std::string& output,
                               ResourceUriError* error) {
        output.clear();
        auto fail = [&](ResourceUriError code) {
            if (error) *error = code;
            output.clear();
            return false;
        };
        if (input.empty()) return fail(ResourceUriError::EmptyPath);

        // Reject embedded NULs before doing any segment work.
        if (input.find('\0') != std::string_view::npos)
            return fail(ResourceUriError::InvalidCharacter);

        std::string path;
        path.reserve(input.size());
        for (const char raw : input) {
            path.push_back(raw == '\\' ? '/' : raw);
        }

        size_t start = 0;
        while (start <= path.size()) {
            const size_t slash = path.find('/', start);
            const size_t end = slash == std::string::npos ? path.size() : slash;
            const std::string_view segment(path.data() + start, end - start);
            if (!segment.empty() && segment != ".") {
                if (segment == "..") return fail(ResourceUriError::Traversal);
                if (!output.empty()) output.push_back('/');
                output.append(segment);
            }
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
        if (output.empty()) return fail(ResourceUriError::EmptyPath);
        if (error) *error = ResourceUriError::None;
        return true;
    }

    ResourceUriParseResult parseResourceUri(std::string_view input) {
        ResourceUriParseResult result;
        if (input.empty()) {
            result.error = ResourceUriError::Empty;
            return result;
        }
        if (!hasMountScheme(input)) {
            result.error = ResourceUriError::InvalidScheme;
            return result;
        }

        std::string_view remainder = input.substr(kMountScheme.size());
        // Backslashes are accepted as URI separators, including between mount
        // id and resource path.
        std::string normalized;
        normalized.reserve(remainder.size());
        for (const char raw : remainder) normalized.push_back(raw == '\\' ? '/' : raw);
        remainder = normalized;

        const size_t slash = remainder.find('/');
        if (slash == std::string_view::npos) {
            result.error = validMountId(remainder) ? ResourceUriError::EmptyPath
                                                   : ResourceUriError::EmptyMount;
            return result;
        }

        const std::string_view mountId = remainder.substr(0, slash);
        if (!validMountId(mountId)) {
            result.error = ResourceUriError::EmptyMount;
            return result;
        }

        const std::string_view rawPath = remainder.substr(slash + 1);
        std::string path;
        ResourceUriError pathError = ResourceUriError::None;
        if (!normalizeResourcePath(rawPath, path, &pathError)) {
            result.error = pathError;
            return result;
        }

        result.uri = ResourceUri{std::string(mountId), std::move(path)};
        result.error = ResourceUriError::None;
        return result;
    }

    std::string ResourceUri::toString() const {
        if (!explicitMount()) return path;
        return resourceUriString(mountId, path);
    }

} // namespace core::package
