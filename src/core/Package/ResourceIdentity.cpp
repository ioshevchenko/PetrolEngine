#include "ResourceIdentity.hpp"

#include <string>

namespace core::package {
    namespace {
        void appendField(std::string& out, std::string_view value) {
            out += std::to_string(value.size());
            out += ':';
            out.append(value);
            out += '|';
        }
    }

    std::string ResourceIdentity::cacheKey() const {
        std::string key = "res|";
        appendField(key, mountId);
        key += std::to_string(generation);
        key += '|';
        key += std::to_string(pathHash);
        key += '|';
        key += std::to_string(extHash);
        key += '|';
        appendField(key, variant);
        appendField(key, path);
        return key;
    }

    std::string ResourceIdentity::canonicalUri() const {
        if (!valid()) return path;
        return resourceUriString(mountId, path);
    }

    std::size_t ResourceIdentityHash::operator()(const ResourceIdentity& identity) const noexcept {
        return std::hash<std::string>{}(identity.cacheKey());
    }

} // namespace core::package
