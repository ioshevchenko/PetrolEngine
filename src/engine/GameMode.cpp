#include "GameMode.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace core {
namespace {
namespace fs = std::filesystem;

fs::path pathFromUtf8(std::string_view value) {
    return fs::path(std::u8string(value.begin(), value.end()));
}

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

    std::string stringArray() {
        std::string value = string();
        return value;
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
        while (begin < end && *begin >= '0' && *begin <= '9') ++begin;
        uint32_t value = 0;
        const auto [parsed, error] = std::from_chars(m_input.data(), begin, value);
        if (error != std::errc{} || parsed != begin) fail("invalid integer");
        m_input.remove_prefix(static_cast<size_t>(begin - m_input.data()));
        return value;
    }

    std::string rawValue() {
        skipSpace();
        const auto* start = m_input.data();
        skipValue();
        return std::string(start, static_cast<size_t>(m_input.data() - start));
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
        const auto start = m_input.size();
        if (!m_input.empty() && (m_input.front() == '-' || m_input.front() == '+'))
            m_input.remove_prefix(1);
        bool digits = false;
        while (!m_input.empty()) {
            const char c = m_input.front();
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                m_input.remove_prefix(1);
                digits = true;
            } else {
                break;
            }
        }
        if (!digits || m_input.size() == start) fail("invalid value");
    }

    void finish() {
        skipSpace();
        if (!m_input.empty()) fail("trailing characters");
    }

    [[noreturn]] void fail(const char* message) const {
        throw std::runtime_error(std::string("invalid mode manifest JSON: ") + message);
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
        if (!take(ch)) fail("unexpected token");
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

struct SearchRoots {
    std::vector<fs::path> dirs;
};

SearchRoots searchRoots(const fs::path& workingDir, const fs::path& basePath) {
    SearchRoots roots;
    auto add = [&](const fs::path& dir) {
        if (dir.empty()) return;
        std::error_code ec;
        const fs::path normalized = fs::weakly_canonical(dir, ec);
        const fs::path candidate = ec ? dir.lexically_normal() : normalized;
        for (const auto& existing : roots.dirs)
            if (existing == candidate) return;
        roots.dirs.push_back(candidate);
    };
    add(workingDir);
    add(basePath);
    return roots;
}

std::vector<fs::path> defaultManifestPaths(const fs::path& workingDir, const fs::path& basePath) {
    std::vector<fs::path> files;
    for (const auto& root : searchRoots(workingDir, basePath).dirs) {
        for (const auto& rel : {fs::path("mode.json"), fs::path("config/mode.json")}) {
            const auto file = root / rel;
            std::error_code ec;
            if (fs::is_regular_file(file, ec)) files.push_back(file);
        }
    }
    return files;
}

void appendJsonFiles(const fs::path& dir, std::vector<fs::path>& files) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> dirFiles;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".json") continue;
        dirFiles.push_back(entry.path());
    }
    std::sort(dirFiles.begin(), dirFiles.end());
    for (auto& file : dirFiles) files.push_back(std::move(file));
}

void appendFileIfPresent(const fs::path& file, std::vector<fs::path>& files) {
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) files.push_back(file);
}

std::vector<fs::path> discoveredManifestPaths(
        const fs::path& workingDir,
        const fs::path& basePath,
        const std::vector<fs::path>& extraModeRoots) {
    std::vector<fs::path> files = defaultManifestPaths(workingDir, basePath);
    for (const auto& root : searchRoots(workingDir, basePath).dirs) {
        for (const auto& rel : {fs::path("modes"), fs::path("config/modes")}) {
            appendJsonFiles(root / rel, files);
        }
    }
    for (const auto& root : extraModeRoots) {
        if (root.empty()) continue;
        appendFileIfPresent(root / "mode.json", files);
        appendJsonFiles(root / "modes", files);
    }
    std::set<fs::path> seen;
    std::vector<fs::path> unique;
    for (auto& file : files) {
        std::error_code ec;
        const auto canonical = fs::weakly_canonical(file, ec);
        const fs::path key = ec ? file.lexically_normal() : canonical;
        if (seen.insert(key).second) unique.push_back(std::move(file));
    }
    return unique;
}

} // namespace

GameModeManifest parseGameModeManifest(std::string_view json, std::string_view sourceName) {
    try {
        JsonReader reader(json);
        GameModeManifest manifest;
        reader.object([&](std::string_view key) {
            if (key == "id") manifest.id = reader.string();
            else if (key == "runtime") manifest.runtime = reader.string();
            else if (key == "profile") manifest.profile = reader.string();
            else if (key == "steam_app_id") manifest.steamAppId = reader.unsignedInteger();
            else if (key == "mounts") reader.stringList(manifest.mounts);
            else if (key == "optional_mounts") reader.stringList(manifest.optionalMounts);
            else if (key == "assembly") manifest.assembly = reader.string();
            else if (key == "assets") manifest.assetsDir = pathFromUtf8(reader.string());
            else if (key == "extensions") {
                reader.object([&](std::string_view extensionKey) {
                    manifest.extensions[std::string(extensionKey)] = reader.rawValue();
                });
            }
            else reader.skipValue();
        });
        reader.finish();
        if (manifest.id.empty()) throw std::runtime_error("missing required field 'id'");
        if (manifest.runtime.empty()) throw std::runtime_error("missing required field 'runtime'");
        if (manifest.profile.empty()) throw std::runtime_error("missing required field 'profile'");
        for (const auto& id : manifest.mounts)
            if (id.empty()) throw std::runtime_error("empty mount id");
        for (const auto& id : manifest.optionalMounts) {
            if (id.empty()) throw std::runtime_error("empty optional mount id");
            if (std::find(manifest.mounts.begin(), manifest.mounts.end(), id) !=
                manifest.mounts.end())
                throw std::runtime_error("mount id '" + id +
                                         "' is listed in both mounts and optional_mounts");
        }
        return manifest;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(sourceName) + ": " + error.what());
    }
}

GameModeManifest loadGameModeManifest(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("could not open game mode manifest: " + path.string());
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    auto manifest = parseGameModeManifest(text, path.string());
    manifest.sourcePath = path;
    const auto parent = path.parent_path();
    if (!manifest.assembly.empty() && parent != fs::path{}) {
        const fs::path assembly = pathFromUtf8(manifest.assembly);
        if (assembly.is_relative()) manifest.assembly = (parent / assembly).string();
    }
    if (!manifest.assetsDir.empty() && manifest.assetsDir.is_relative() && parent != fs::path{})
        manifest.assetsDir = parent / manifest.assetsDir;
    return manifest;
}

std::optional<std::string_view> GameModeManifest::extensionJson(std::string_view key) const {
    const auto found = extensions.find(std::string(key));
    if (found == extensions.end()) return std::nullopt;
    return std::string_view(found->second);
}

std::optional<GameModeManifest> findDefaultGameMode(const fs::path& workingDir,
                                                    const fs::path& basePath) {
    for (const auto& file : defaultManifestPaths(workingDir, basePath))
        return loadGameModeManifest(file);
    return std::nullopt;
}

std::vector<GameModeManifest> discoverGameModes(
        const fs::path& workingDir,
        const fs::path& basePath,
        const std::vector<fs::path>& extraModeRoots) {
    std::vector<GameModeManifest> modes;
    std::set<std::string> seenIds;
    for (const auto& file : discoveredManifestPaths(workingDir, basePath, extraModeRoots)) {
        try {
            auto manifest = loadGameModeManifest(file);
            if (seenIds.insert(manifest.id).second)
                modes.push_back(std::move(manifest));
        } catch (const std::exception&) {
            // Ignore unreadable/invalid unrelated JSON files while listing modes.
        }
    }
    std::sort(modes.begin(), modes.end(), [](const GameModeManifest& a, const GameModeManifest& b) {
        return a.id < b.id;
    });
    return modes;
}

std::optional<GameModeManifest> resolveGameMode(
        std::string_view selector,
        const fs::path& workingDir,
        const fs::path& basePath,
        const std::vector<fs::path>& extraModeRoots) {
    if (selector.empty()) return findDefaultGameMode(workingDir, basePath);

    const fs::path candidate = pathFromUtf8(selector);
    std::error_code ec;
    if (fs::is_regular_file(candidate, ec)) return loadGameModeManifest(candidate);
    if (fs::is_regular_file(workingDir / candidate, ec))
        return loadGameModeManifest(workingDir / candidate);
    if (fs::is_regular_file(basePath / candidate, ec))
        return loadGameModeManifest(basePath / candidate);

    const auto modes = discoverGameModes(workingDir, basePath, extraModeRoots);
    for (const auto& mode : modes)
        if (mode.id == selector) return mode;

    std::string available;
    for (const auto& mode : modes) {
        if (!available.empty()) available += ", ";
        available += mode.id;
    }
    throw std::runtime_error("unknown game mode '" + std::string(selector) + "'" +
                             (available.empty() ? "" : "; available: " + available));
}

} // namespace core
