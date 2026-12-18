#include "ModuleManifest.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace core {
namespace {

bool isAsciiDigit(char ch) {
    return ch >= '0' && ch <= '9';
}

bool isAllDigits(std::string_view text) {
    if (text.empty()) return false;
    for (char ch : text)
        if (!isAsciiDigit(ch)) return false;
    return true;
}

bool isIdentifierChar(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= 'a' && ch <= 'z') || ch == '-';
}

void validateIdentifiers(std::string_view text, bool prerelease, std::string_view original) {
    if (text.empty())
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': empty identifier list");
    size_t start = 0;
    while (start <= text.size()) {
        const auto dot = text.find('.', start);
        const auto part = dot == std::string_view::npos ? text.substr(start) : text.substr(start, dot - start);
        if (part.empty())
            throw std::runtime_error("invalid semantic version '" + std::string(original) + "': empty identifier");
        for (char ch : part)
            if (!isIdentifierChar(ch))
                throw std::runtime_error("invalid semantic version '" + std::string(original) +
                                         "': invalid identifier character");
        if (prerelease && isAllDigits(part) && part.size() > 1 && part.front() == '0')
            throw std::runtime_error("invalid semantic version '" + std::string(original) +
                                     "': numeric prerelease identifier has leading zero");
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
}

uint32_t parseVersionPart(std::string_view part, std::string_view original, const char* label) {
    if (part.empty())
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': missing " + label);
    if (!isAllDigits(part))
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': non-numeric " + label);
    if (part.size() > 1 && part.front() == '0')
        throw std::runtime_error("invalid semantic version '" + std::string(original) +
                                 "': leading zero in " + label);
    uint32_t value = 0;
    const auto* begin = part.data();
    const auto* end = part.data() + part.size();
    const auto [parsed, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || parsed != end)
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': " + label + " out of range");
    return value;
}

std::string_view trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) return {};
    const auto end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

// Minimal streaming JSON reader covering objects, arrays, strings, unsigned integers,
// booleans/null, and skipping unknown values. No external dependency.
class JsonReader {
public:
    explicit JsonReader(std::string_view input) : m_input(input) {
        if (m_input.starts_with("\xef\xbb\xbf")) m_input.remove_prefix(3);
    }

    template<class ReadField>
    void object(ReadField readField) {
        expect('{');
        if (take('}')) return;
        do {
            skipSpace();
            if (m_input.empty() || m_input.front() != '"') fail("expected object key");
            const auto key = string();
            expect(':');
            readField(key);
        } while (take(','));
        expect('}');
    }

    template<class ReadElement>
    void array(ReadElement readElement) {
        expect('[');
        if (take(']')) return;
        do {
            readElement();
        } while (take(','));
        expect(']');
    }

    std::string string() {
        expect('"');
        std::string result;
        while (!m_input.empty()) {
            const char ch = next();
            if (ch == '"') return result;
            if (static_cast<unsigned char>(ch) < 0x20) fail("control character in string");
            if (ch != '\\') {
                result += ch;
                continue;
            }
            switch (next()) {
                case '"': result += '"'; break;
                case '\\': result += '\\'; break;
                case '/': result += '/'; break;
                case 'b': result += '\b'; break;
                case 'f': result += '\f'; break;
                case 'n': result += '\n'; break;
                case 'r': result += '\r'; break;
                case 't': result += '\t'; break;
                case 'u': appendUnicode(result); break;
                default: fail("invalid string escape");
            }
        }
        fail("unterminated string");
    }

    void stringList(std::vector<std::string>& out) {
        array([&] { out.push_back(string()); });
    }

    uint32_t unsignedInteger() {
        skipSpace();
        if (m_input.empty()) fail("expected integer");
        if (m_input.front() < '0' || m_input.front() > '9') fail("expected non-negative integer");
        const auto* begin = m_input.data();
        const auto* end = m_input.data() + m_input.size();
        const auto* cursor = begin;
        while (cursor < end && *cursor >= '0' && *cursor <= '9') ++cursor;
        if (cursor - begin > 1 && *begin == '0') fail("invalid integer: leading zero");
        if (cursor < end && (*cursor == '.' || *cursor == 'e' || *cursor == 'E'))
            fail("expected integer");
        uint32_t value = 0;
        const auto [parsed, error] = std::from_chars(begin, cursor, value);
        if (error != std::errc{} || parsed != cursor) fail("invalid integer");
        m_input.remove_prefix(static_cast<size_t>(cursor - begin));
        return value;
    }

    void skipValue() {
        skipSpace();
        if (m_input.empty()) fail("expected value");
        const char ch = m_input.front();
        if (ch == '{') {
            object([&](std::string_view) { skipValue(); });
            return;
        }
        if (ch == '[') {
            array([&] { skipValue(); });
            return;
        }
        if (ch == '"') {
            string();
            return;
        }
        if (m_input.starts_with("true")) { m_input.remove_prefix(4); return; }
        if (m_input.starts_with("false")) { m_input.remove_prefix(5); return; }
        if (m_input.starts_with("null")) { m_input.remove_prefix(4); return; }
        const auto startSize = m_input.size();
        if (m_input.front() == '-') m_input.remove_prefix(1);
        if (m_input.empty() || !isAsciiDigit(m_input.front())) fail("invalid value");
        while (!m_input.empty()) {
            const char c = m_input.front();
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                m_input.remove_prefix(1);
            } else {
                break;
            }
        }
        if (m_input.size() == startSize) fail("invalid value");
    }

    void finish() {
        skipSpace();
        if (!m_input.empty()) fail("trailing characters");
    }

    [[noreturn]] void fail(const std::string& message) const {
        throw std::runtime_error("invalid module manifest JSON: " + message);
    }

private:
    void skipSpace() {
        const auto start = m_input.find_first_not_of(" \t\r\n");
        m_input.remove_prefix(start == std::string_view::npos ? m_input.size() : start);
    }

    bool take(char ch) {
        skipSpace();
        if (m_input.empty() || m_input.front() != ch) return false;
        m_input.remove_prefix(1);
        return true;
    }

    void expect(char ch) {
        if (!take(ch)) fail(std::string("expected '") + ch + "'");
    }

    char next() {
        if (m_input.empty()) fail("unexpected end of input");
        const char ch = m_input.front();
        m_input.remove_prefix(1);
        return ch;
    }

    uint32_t hexCodeUnit() {
        if (m_input.size() < 4) fail("short unicode escape");
        const auto* end = m_input.data() + 4;
        uint32_t value = 0;
        const auto [parsed, error] = std::from_chars(m_input.data(), end, value, 16);
        if (error != std::errc{} || parsed != end) fail("invalid unicode escape");
        m_input.remove_prefix(4);
        return value;
    }

    void appendUnicode(std::string& result) {
        uint32_t code = hexCodeUnit();
        if (code >= 0xd800 && code <= 0xdbff) {
            if (next() != '\\' || next() != 'u') fail("unpaired surrogate");
            const auto tail = hexCodeUnit();
            if (tail < 0xdc00 || tail > 0xdfff) fail("invalid surrogate pair");
            code = 0x10000 + ((code - 0xd800) << 10) + (tail - 0xdc00);
        } else if (code >= 0xdc00 && code <= 0xdfff) {
            fail("unpaired surrogate");
        }

        if (code <= 0x7f) {
            result += static_cast<char>(code);
            return;
        }
        const unsigned extra = code <= 0x7ff ? 1 : code <= 0xffff ? 2 : 3;
        const unsigned prefix = extra == 1 ? 0xc0 : extra == 2 ? 0xe0 : 0xf0;
        result += static_cast<char>(prefix | (code >> (extra * 6)));
        for (unsigned i = extra; i > 0; --i)
            result += static_cast<char>(0x80 | ((code >> ((i - 1) * 6)) & 0x3f));
    }

    std::string_view m_input;
};

ModuleDependency parseDependency(JsonReader& reader, const std::string& moduleId, const char* fieldName) {
    ModuleDependency dependency;
    bool hasId = false;
    std::optional<std::string> constraintText;
    reader.object([&](std::string_view key) {
        if (key == "id") {
            dependency.id = reader.string();
            hasId = true;
        } else if (key == "version") {
            constraintText = reader.string();
        } else {
            reader.skipValue();
        }
    });
    if (!hasId || dependency.id.empty())
        throw std::runtime_error(std::string("missing or empty 'id' in ") + fieldName +
                                 " entry of module '" + moduleId + "'");
    if (constraintText) {
        try {
            dependency.constraint = VersionConstraint::parse(*constraintText);
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string("invalid version constraint for ") + fieldName +
                                     " '" + dependency.id + "' in module '" + moduleId +
                                     "': " + error.what());
        }
    }
    return dependency;
}

void validateDependencyList(const std::vector<ModuleDependency>& deps,
                            const std::string& moduleId,
                            const char* fieldName) {
    std::set<std::string> seen;
    for (const auto& dep : deps) {
        if (dep.id.empty())
            throw std::runtime_error(std::string("empty dependency id in ") + fieldName +
                                     " of module '" + moduleId + "'");
        if (!seen.insert(dep.id).second)
            throw std::runtime_error(std::string("duplicate dependency '") + dep.id + "' in " +
                                     fieldName + " of module '" + moduleId + "'");
    }
}

void validateStringList(const std::vector<std::string>& values,
                        const std::string& moduleId,
                        const char* fieldName) {
    for (const auto& value : values) {
        if (value.empty())
            throw std::runtime_error(std::string("empty entry in '") + fieldName +
                                     "' of module '" + moduleId + "'");
    }
}

} // namespace

Version Version::parse(std::string_view text) {
    const auto original = text;
    if (text.empty())
        throw std::runtime_error("invalid semantic version: empty string");

    std::string_view build;
    if (const auto plus = text.find('+'); plus != std::string_view::npos) {
        build = text.substr(plus + 1);
        text = text.substr(0, plus);
        validateIdentifiers(build, false, original);
    }

    std::string_view prerelease;
    if (const auto dash = text.find('-'); dash != std::string_view::npos) {
        prerelease = text.substr(dash + 1);
        text = text.substr(0, dash);
        validateIdentifiers(prerelease, true, original);
    }

    const auto firstDot = text.find('.');
    if (firstDot == std::string_view::npos)
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': expected MAJOR.MINOR.PATCH");
    const auto secondDot = text.find('.', firstDot + 1);
    if (secondDot == std::string_view::npos || text.find('.', secondDot + 1) != std::string_view::npos)
        throw std::runtime_error("invalid semantic version '" + std::string(original) + "': expected MAJOR.MINOR.PATCH");

    Version version;
    version.major = parseVersionPart(text.substr(0, firstDot), original, "major version");
    version.minor = parseVersionPart(text.substr(firstDot + 1, secondDot - firstDot - 1), original, "minor version");
    version.patch = parseVersionPart(text.substr(secondDot + 1), original, "patch version");
    version.prerelease = std::string(prerelease);
    version.build = std::string(build);
    return version;
}

std::optional<Version> Version::tryParse(std::string_view text) noexcept {
    try {
        return parse(text);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::string Version::toString() const {
    std::string result = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    if (!prerelease.empty()) result += "-" + prerelease;
    if (!build.empty()) result += "+" + build;
    return result;
}

int Version::compare(const Version& other) const noexcept {
    if (major != other.major) return major < other.major ? -1 : 1;
    if (minor != other.minor) return minor < other.minor ? -1 : 1;
    if (patch != other.patch) return patch < other.patch ? -1 : 1;

    if (prerelease.empty() || other.prerelease.empty()) {
        if (prerelease.empty() && other.prerelease.empty()) return 0;
        return prerelease.empty() ? 1 : -1;
    }

    auto takeIdentifier = [](std::string_view& remaining) {
        const auto dot = remaining.find('.');
        const auto part = dot == std::string_view::npos ? remaining : remaining.substr(0, dot);
        remaining = dot == std::string_view::npos ? std::string_view{} : remaining.substr(dot + 1);
        return part;
    };

    std::string_view left = prerelease;
    std::string_view right = other.prerelease;
    while (!left.empty() && !right.empty()) {
        const auto leftId = takeIdentifier(left);
        const auto rightId = takeIdentifier(right);
        const bool leftNumeric = isAllDigits(leftId);
        const bool rightNumeric = isAllDigits(rightId);
        if (leftNumeric && rightNumeric) {
            if (leftId.size() != rightId.size()) return leftId.size() < rightId.size() ? -1 : 1;
            const int cmp = leftId.compare(rightId);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
        } else if (leftNumeric != rightNumeric) {
            return leftNumeric ? -1 : 1;
        } else {
            const int cmp = leftId.compare(rightId);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
        }
    }
    if (!left.empty()) return 1;
    if (!right.empty()) return -1;
    return 0;
}

VersionConstraint VersionConstraint::parse(std::string_view text) {
    const auto trimmed = trim(text);
    if (trimmed.empty())
        throw std::runtime_error("empty version constraint");
    if (trimmed == "*") return VersionConstraint{Op::Any, {}};

    Op op = Op::Exact;
    std::string_view rest = trimmed;
    if (rest.starts_with(">=")) {
        op = Op::GreaterOrEqual;
        rest.remove_prefix(2);
    } else if (rest.starts_with("<=")) {
        op = Op::LessOrEqual;
        rest.remove_prefix(2);
    } else if (rest.starts_with(">")) {
        op = Op::Greater;
        rest.remove_prefix(1);
    } else if (rest.starts_with("<")) {
        op = Op::Less;
        rest.remove_prefix(1);
    } else if (rest.starts_with("=")) {
        op = Op::Exact;
        rest.remove_prefix(1);
    } else if (rest.starts_with("^")) {
        op = Op::Caret;
        rest.remove_prefix(1);
    } else if (rest.starts_with("~")) {
        op = Op::Tilde;
        rest.remove_prefix(1);
    }

    rest = trim(rest);
    if (rest.empty())
        throw std::runtime_error("invalid version constraint '" + std::string(trimmed) + "': missing version");
    return VersionConstraint{op, Version::parse(rest)};
}

std::optional<VersionConstraint> VersionConstraint::tryParse(std::string_view text) noexcept {
    try {
        return parse(text);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool VersionConstraint::matches(const Version& candidate) const noexcept {
    switch (op) {
        case Op::Any:
            return true;
        case Op::Exact:
            return candidate.compare(version) == 0;
        case Op::GreaterOrEqual:
            return candidate.compare(version) >= 0;
        case Op::LessOrEqual:
            return candidate.compare(version) <= 0;
        case Op::Greater:
            return candidate.compare(version) > 0;
        case Op::Less:
            return candidate.compare(version) < 0;
        case Op::Caret: {
            if (candidate.compare(version) < 0) return false;
            if (version.major > 0) return candidate.major == version.major;
            if (version.minor > 0) return candidate.major == 0 && candidate.minor == version.minor;
            return candidate.major == 0 && candidate.minor == 0 && candidate.patch == version.patch;
        }
        case Op::Tilde:
            return candidate.compare(version) >= 0 &&
                   candidate.major == version.major && candidate.minor == version.minor;
    }
    return false;
}

std::string VersionConstraint::toString() const {
    switch (op) {
        case Op::Any: return "*";
        case Op::Exact: return "=" + version.toString();
        case Op::GreaterOrEqual: return ">=" + version.toString();
        case Op::LessOrEqual: return "<=" + version.toString();
        case Op::Greater: return ">" + version.toString();
        case Op::Less: return "<" + version.toString();
        case Op::Caret: return "^" + version.toString();
        case Op::Tilde: return "~" + version.toString();
    }
    return "*";
}

bool ModuleManifest::supportsPlatform(std::string_view platform) const noexcept {
    if (platforms.empty()) return true;
    for (const auto& platformEntry : platforms) {
        if (std::string_view(platformEntry) == platform) return true;
    }
    return false;
}

ModuleManifest parseModuleManifest(std::string_view json, std::string_view sourceName) {
    try {
        JsonReader reader(json);
        ModuleManifest manifest;
        bool hasManifestVersion = false;
        bool hasVersion = false;
        bool hasApiVersion = false;

        reader.object([&](std::string_view key) {
            if (key == "manifestVersion") {
                manifest.manifestVersion = reader.unsignedInteger();
                hasManifestVersion = true;
            } else if (key == "id") {
                manifest.id = reader.string();
            } else if (key == "name") {
                manifest.name = reader.string();
            } else if (key == "version") {
                const auto versionText = reader.string();
                manifest.version = Version::parse(versionText);
                hasVersion = true;
            } else if (key == "apiVersion") {
                manifest.apiVersion = reader.unsignedInteger();
                hasApiVersion = true;
            } else if (key == "entry") {
                manifest.entry = reader.string();
            } else if (key == "platforms") {
                reader.stringList(manifest.platforms);
            } else if (key == "depends") {
                reader.array([&] { manifest.depends.push_back(parseDependency(reader, manifest.id, "depends")); });
            } else if (key == "optionalDepends") {
                reader.array([&] {
                    manifest.optionalDepends.push_back(parseDependency(reader, manifest.id, "optionalDepends"));
                });
            } else if (key == "provides") {
                reader.stringList(manifest.provides);
            } else if (key == "capabilities") {
                reader.stringList(manifest.capabilities);
            } else {
                reader.skipValue();
            }
        });
        reader.finish();

        if (!hasManifestVersion)
            throw std::runtime_error("missing required field 'manifestVersion'");
        if (manifest.manifestVersion != kModuleManifestVersion)
            throw std::runtime_error("unsupported manifestVersion " + std::to_string(manifest.manifestVersion) +
                                     " (supported: " + std::to_string(kModuleManifestVersion) + ")");
        if (manifest.id.empty()) throw std::runtime_error("missing required field 'id'");
        if (manifest.name.empty()) throw std::runtime_error("missing required field 'name'");
        if (!hasVersion) throw std::runtime_error("missing required field 'version'");
        if (!hasApiVersion) throw std::runtime_error("missing required field 'apiVersion'");
        if (!manifest.entry.empty()) {
            auto isSymbolStart = [](char ch) {
                return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_';
            };
            auto isSymbolChar = [&](char ch) {
                return isSymbolStart(ch) || isAsciiDigit(ch);
            };
            if (!isSymbolStart(manifest.entry.front()))
                throw std::runtime_error("invalid 'entry' symbol name '" + manifest.entry +
                                         "' in module '" + manifest.id + "'");
            for (char ch : manifest.entry) {
                if (!isSymbolChar(ch))
                    throw std::runtime_error("invalid 'entry' symbol name '" + manifest.entry +
                                             "' in module '" + manifest.id + "'");
            }
        }

        validateStringList(manifest.platforms, manifest.id, "platforms");
        validateDependencyList(manifest.depends, manifest.id, "depends");
        validateDependencyList(manifest.optionalDepends, manifest.id, "optionalDepends");
        for (const auto& dep : manifest.depends)
            for (const auto& optional : manifest.optionalDepends)
                if (dep.id == optional.id)
                    throw std::runtime_error("dependency '" + dep.id +
                                             "' listed in both depends and optionalDepends of module '" +
                                             manifest.id + "'");
        validateStringList(manifest.provides, manifest.id, "provides");
        validateStringList(manifest.capabilities, manifest.id, "capabilities");
        return manifest;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(sourceName) + ": " + error.what());
    }
}

ModuleManifest loadModuleManifest(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("could not open module manifest: " + path.string());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    auto manifest = parseModuleManifest(text, path.string());
    manifest.sourcePath = path;
    return manifest;
}

bool isApiVersionCompatible(uint32_t moduleApiVersion, uint32_t hostApiVersion) noexcept {
    return moduleApiVersion == hostApiVersion;
}

void ModuleManifestRegistry::add(ModuleManifest manifest) {
    if (manifest.id.empty())
        throw std::runtime_error("cannot register module with empty id");
    if (m_modules.contains(manifest.id))
        throw std::runtime_error("duplicate module id '" + manifest.id + "'");
    const auto id = manifest.id;
    m_modules.emplace(id, std::move(manifest));
}

bool ModuleManifestRegistry::contains(std::string_view id) const {
    return find(id) != nullptr;
}

const ModuleManifest* ModuleManifestRegistry::find(std::string_view id) const {
    const auto it = m_modules.find(std::string(id));
    if (it == m_modules.end()) return nullptr;
    return &it->second;
}

std::vector<const ModuleManifest*> ModuleManifestRegistry::findByCapability(
        std::string_view capability) const {
    std::vector<const ModuleManifest*> result;
    for (const auto& [id, manifest] : m_modules) {
        (void)id;
        for (const auto& entry : manifest.capabilities) {
            if (std::string_view(entry) == capability) {
                result.push_back(&manifest);
                break;
            }
        }
    }
    return result;
}

std::vector<const ModuleManifest*> ModuleManifestRegistry::findByProvide(
        std::string_view provide) const {
    std::vector<const ModuleManifest*> result;
    for (const auto& [id, manifest] : m_modules) {
        (void)id;
        for (const auto& entry : manifest.provides) {
            if (std::string_view(entry) == provide) {
                result.push_back(&manifest);
                break;
            }
        }
    }
    return result;
}

std::vector<std::string> ModuleManifestRegistry::ids() const {
    std::vector<std::string> result;
    result.reserve(m_modules.size());
    for (const auto& [id, manifest] : m_modules) result.push_back(id);
    return result;
}

std::size_t ModuleManifestRegistry::size() const noexcept {
    return m_modules.size();
}

bool ModuleManifestRegistry::empty() const noexcept {
    return m_modules.empty();
}

std::vector<const ModuleManifest*> ModuleManifestRegistry::resolveLoadOrder(
        std::string_view platform) const {
    std::map<std::string, const ModuleManifest*> active;
    for (const auto& [id, manifest] : m_modules) {
        if (!platform.empty() && !manifest.supportsPlatform(platform)) continue;
        active.emplace(id, &manifest);
    }

    std::map<std::string, std::set<std::string>> dependents; // dependency id -> dependent ids
    std::map<std::string, std::size_t> indegree;
    for (const auto& [id, manifest] : active) indegree.emplace(id, 0);

    auto addEdge = [&](const std::string& dependencyId, const std::string& dependentId) {
        if (dependents[dependencyId].insert(dependentId).second) {
            ++indegree[dependentId];
        }
    };

    auto checkConstraint = [](const std::string& moduleId,
                             const ModuleDependency& dependency,
                             const ModuleManifest& target,
                             const char* kind) {
        if (!dependency.constraint) return;
        if (!dependency.constraint->matches(target.version)) {
            throw std::runtime_error(std::string("module '") + moduleId + "' " + kind + " '" +
                                     dependency.id + "' " + dependency.constraint->toString() +
                                     " but registered version is " + target.version.toString());
        }
    };

    for (const auto& [id, manifest] : active) {
        for (const auto& dependency : manifest->depends) {
            const auto found = active.find(dependency.id);
            if (found == active.end()) {
                if (!platform.empty() && m_modules.contains(dependency.id)) {
                    throw std::runtime_error("module '" + id + "' requires '" + dependency.id +
                                             "' which is not available on platform '" +
                                             std::string(platform) + "'");
                }
                throw std::runtime_error("module '" + id + "' requires '" + dependency.id +
                                         "' which is not registered");
            }
            checkConstraint(id, dependency, *found->second, "requires");
            addEdge(dependency.id, id);
        }
        for (const auto& dependency : manifest->optionalDepends) {
            const auto found = active.find(dependency.id);
            if (found == active.end()) continue; // optional dependency absent: ignore
            checkConstraint(id, dependency, *found->second, "optionally depends on");
            addEdge(dependency.id, id);
        }
    }

    std::set<std::string> ready;
    for (const auto& [id, degree] : indegree) {
        if (degree == 0) ready.insert(id);
    }

    std::vector<const ModuleManifest*> order;
    order.reserve(active.size());
    while (!ready.empty()) {
        const auto id = *ready.begin();
        ready.erase(ready.begin());
        order.push_back(active.at(id));

        const auto found = dependents.find(id);
        if (found == dependents.end()) continue;
        for (const auto& dependentId : found->second) {
            const auto degree = indegree.find(dependentId);
            if (degree == indegree.end()) continue;
            if (--degree->second == 0) ready.insert(dependentId);
        }
    }

    if (order.size() != active.size()) {
        std::string cycleIds;
        for (const auto& [id, degree] : indegree) {
            if (degree == 0) continue;
            if (!cycleIds.empty()) cycleIds += ", ";
            cycleIds += id;
        }
        throw std::runtime_error("dependency cycle detected among modules: " + cycleIds);
    }
    return order;
}

std::vector<const ModuleManifest*> ModuleManifestRegistry::resolveLoadOrderForApi(
        uint32_t hostApiVersion, std::string_view platform) const {
    for (const auto& [id, manifest] : m_modules) {
        if (!platform.empty() && !manifest.supportsPlatform(platform)) continue;
        if (!isApiVersionCompatible(manifest.apiVersion, hostApiVersion)) {
            throw std::runtime_error("module '" + id + "' targets apiVersion " +
                                     std::to_string(manifest.apiVersion) +
                                     " but host API version is " + std::to_string(hostApiVersion));
        }
    }
    return resolveLoadOrder(platform);
}

} // namespace core
