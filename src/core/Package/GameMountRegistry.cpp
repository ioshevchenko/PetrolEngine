#include "GameMountRegistry.hpp"
#include "GameDiscovery.hpp"
#include "MountManager.hpp"

#include <charconv>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>

namespace core::package {
    namespace {
        namespace fs = std::filesystem;

        // The mounts.json schema only uses objects, arrays, strings and booleans.
        class ConfigReader {
        public:
            explicit ConfigReader(std::string_view input) : m_input(input) {
                if (m_input.starts_with("\xef\xbb\xbf")) m_input.remove_prefix(3);
            }

            template<class ReadField>
            void object(ReadField readField) {
                expect('{');
                if (take('}')) return;
                do {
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
                    if (static_cast<unsigned char>(ch) < 0x20) fail();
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
                    default: fail();
                    }
                }
                fail();
            }

            fs::path path() {
                const auto value = string();
                if (value.find('\0') != std::string::npos) fail();
                return fs::path(std::u8string(value.begin(), value.end()));
            }

            bool boolean() {
                skipSpace();
                if (m_input.starts_with("true")) {
                    m_input.remove_prefix(4);
                    return true;
                }
                if (!m_input.starts_with("false")) fail();
                m_input.remove_prefix(5);
                return false;
            }

            void finish() {
                skipSpace();
                if (!m_input.empty()) fail();
            }

            [[noreturn]] static void fail() { throw std::runtime_error("invalid mounts.json"); }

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
                if (!take(ch)) fail();
            }

            char next() {
                if (m_input.empty()) fail();
                const char ch = m_input.front();
                m_input.remove_prefix(1);
                return ch;
            }

            uint32_t hexCodeUnit() {
                if (m_input.size() < 4) fail();
                const auto* end = m_input.data() + 4;
                uint32_t value = 0;
                const auto [parsed, error] = std::from_chars(m_input.data(), end, value, 16);
                if (error != std::errc{} || parsed != end) fail();
                m_input.remove_prefix(4);
                return value;
            }

            void appendUnicode(std::string& result) {
                uint32_t code = hexCodeUnit();
                if (code >= 0xd800 && code <= 0xdbff) {
                    if (next() != '\\' || next() != 'u') fail();
                    const auto tail = hexCodeUnit();
                    if (tail < 0xdc00 || tail > 0xdfff) fail();
                    code = 0x10000 + ((code - 0xd800) << 10) + (tail - 0xdc00);
                } else if (code >= 0xdc00 && code <= 0xdfff) {
                    fail();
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

        void writeString(std::ostream& out, std::string_view value) {
            constexpr char hex[] = "0123456789abcdef";
            out.put('"');
            for (const unsigned char ch : value) {
                if (ch == '"' || ch == '\\') out.put('\\');
                if (ch < 0x20) out << "\\u00" << hex[ch >> 4] << hex[ch & 0xf];
                else out.put(static_cast<char>(ch));
            }
            out.put('"');
        }

        void writePath(std::ostream& out, const fs::path& path) {
            const auto utf8 = path.u8string();
            writeString(out, {reinterpret_cast<const char*>(utf8.data()), utf8.size()});
        }

        bool validId(std::string_view id) {
            return !id.empty() && !id.starts_with("directory/") && id.find('\0') == std::string_view::npos;
        }

        bool isDiscoveryRootKey(
            std::string_view key,
            const std::vector<std::shared_ptr<const GameDiscoveryProvider>>& providers) {
            if (key == "discoveryRoot") return true;
            for (const auto& provider : providers) {
                const auto providerKey = provider->configRootKey();
                if (!providerKey.empty() && key == providerKey) return true;
            }
            // Neutral compatibility for legacy provider root keys (for example
            // `steamRoot`) when the corresponding provider module is not built in.
            constexpr std::string_view suffix = "Root";
            return key.size() > suffix.size() && key.ends_with(suffix);
        }

        std::string defaultDiscoveryRootKey(
            const std::vector<std::shared_ptr<const GameDiscoveryProvider>>& providers) {
            for (const auto& provider : providers) {
                const auto key = provider->configRootKey();
                if (!key.empty()) return std::string(key);
            }
            return "discoveryRoot";
        }
    }

    GameMountRegistry::GameMountRegistry(MountManager& manager) : m_manager(manager) {}

    GameMountRegistry::~GameMountRegistry() {
        for (auto& [id, entry] : m_entries) deactivate(id, entry);
    }

    bool GameMountRegistry::registerMount(std::unique_ptr<IGameMount> mount) {
        if (!mount || !validId(mount->id())) return false;
        const std::string id(mount->id());
        std::lock_guard lock(m_mutex);
        m_settings.try_emplace(id);
        const bool required = m_requiredIds.find(id) != m_requiredIds.end();
        return m_entries.try_emplace(id, Entry{std::move(mount), {}, required}).second;
    }

    void GameMountRegistry::setMountRequired(std::string_view id, bool required) {
        if (!validId(id)) return;
        std::lock_guard lock(m_mutex);
        if (required) m_requiredIds.emplace(std::string(id));
        else m_requiredIds.erase(std::string(id));
        const auto found = m_entries.find(id);
        if (found != m_entries.end()) found->second.required = required;
    }

    bool GameMountRegistry::isMountRequired(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        return m_requiredIds.find(id) != m_requiredIds.end();
    }

    void GameMountRegistry::discoverAll() {
        std::lock_guard lock(m_mutex);
        GameDiscoveryContext ctx(m_discoveryRoot, m_libraryPaths);
        discoverLocked(ctx);
    }

    void GameMountRegistry::discoverAll(GameDiscoveryContext ctx) {
        std::lock_guard lock(m_mutex);
        discoverLocked(ctx);
    }

    void GameMountRegistry::discoverLocked(GameDiscoveryContext& ctx) {
        for (auto& [id, entry] : m_entries) {
            const auto& path = m_settings.at(id).path;
            if (!path.empty()) ctx.setOverridePath(id, path);
            entry.mount->initialize(ctx);
        }
    }

    bool GameMountRegistry::activate(const std::string& id, Entry& entry, int priority) {
        if (entry.source) return true;
        if (!entry.mount->isInstalled()) return false;
        try {
            auto source = entry.mount->mount();
            if (source && m_manager.mount(id, source, priority)) {
                entry.source = std::move(source);
                return true;
            }
        } catch (...) {
            entry.mount->unmount();
            throw;
        }
        entry.mount->unmount();
        return false;
    }

    void GameMountRegistry::deactivate(std::string_view id, Entry& entry) {
        if (!entry.source) return;
        m_manager.unmount(id);
        entry.source.reset();
        entry.mount->unmount();
    }

    bool GameMountRegistry::enableMount(std::string_view id, int priority) {
        std::lock_guard lock(m_mutex);
        const auto found = m_entries.find(id);
        if (found == m_entries.end()) return false;
        if (found->second.source) {
            (void)m_manager.setPriority(found->first, priority);
            m_settings.at(found->first).enabled = true;
            return true;
        }
        if (!activate(found->first, found->second, priority)) return false;
        m_settings.at(found->first).enabled = true;
        return true;
    }

    bool GameMountRegistry::disableMount(std::string_view id) {
        std::lock_guard lock(m_mutex);
        const auto found = m_entries.find(id);
        if (found == m_entries.end() || found->second.required) return false;
        deactivate(id, found->second);
        m_settings.at(found->first).enabled = false;
        return true;
    }

    bool GameMountRegistry::isInstalled(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        const auto found = m_entries.find(id);
        return found != m_entries.end() && found->second.mount->isInstalled();
    }

    std::vector<GameMountRegistry::Status> GameMountRegistry::listMounts() const {
        std::lock_guard lock(m_mutex);
        std::vector<Status> result;
        result.reserve(m_entries.size());
        for (const auto& [id, entry] : m_entries) {
            const auto& mount = *entry.mount;
            result.push_back({id, std::string(mount.title()), mount.steamAppId(), mount.isInstalled(),
                              static_cast<bool>(entry.source), entry.required, mount.installDirectory()});
        }
        return result;
    }

    std::shared_ptr<IPackageSource> GameMountRegistry::sourceFor(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        const auto found = m_entries.find(id);
        return found == m_entries.end() ? nullptr : found->second.source;
    }

    std::optional<AssetData> GameMountRegistry::readFrom(std::string_view id, uint64_t pathHash, uint64_t extHash) const {
        if (const auto source = sourceFor(id)) return source->read(pathHash, extHash);
        return std::nullopt;
    }

    void GameMountRegistry::loadConfig(const fs::path& file) {
        std::ifstream input(file, std::ios::binary);
        if (!input) throw std::runtime_error("could not open mounts.json");
        const std::string text{std::istreambuf_iterator<char>(input), {}};
        const auto providers = GameDiscoveryProviderRegistry::instance().providers();
        ConfigReader reader(text);
        decltype(m_settings) settings;
        fs::path discoveryRoot;
        std::string discoveryRootKey;
        std::vector<fs::path> libraryPaths;
        bool hasDiscoveryRootKey = false;
        reader.object([&](std::string_view key) {
            if (isDiscoveryRootKey(key, providers)) {
                if (hasDiscoveryRootKey) ConfigReader::fail();
                hasDiscoveryRootKey = true;
                discoveryRootKey = std::string(key);
                discoveryRoot = reader.path();
            }
            else if (key == "libraryPaths") reader.array([&] { libraryPaths.push_back(reader.path()); });
            else if (key == "mounts") {
                reader.array([&] {
                    std::string id;
                    std::optional<bool> enabled;
                    fs::path path;
                    reader.object([&](std::string_view field) {
                        if (field == "id") id = reader.string();
                        else if (field == "enabled") enabled = reader.boolean();
                        else if (field == "path") path = reader.path();
                        else ConfigReader::fail();
                    });
                    if (!validId(id) || !enabled ||
                        !settings.try_emplace(std::move(id), Setting{*enabled, std::move(path)}).second)
                        ConfigReader::fail();
                });
            } else {
                ConfigReader::fail();
            }
        });
        reader.finish();

        std::lock_guard lock(m_mutex);
        for (const auto& [id, entry] : m_entries) settings.try_emplace(id);
        m_settings = std::move(settings);
        m_discoveryRoot = std::move(discoveryRoot);
        m_discoveryRootKey = std::move(discoveryRootKey);
        m_libraryPaths = std::move(libraryPaths);
    }

    void GameMountRegistry::saveConfig(const fs::path& file) const {
        const auto providers = GameDiscoveryProviderRegistry::instance().providers();
        auto rootKey = defaultDiscoveryRootKey(providers);
        std::lock_guard lock(m_mutex);
        if (!m_discoveryRootKey.empty()) rootKey = m_discoveryRootKey;
        auto temporary = file;
        temporary += ".tmp-" + std::to_string(std::random_device{}());
        try {
            std::ofstream out;
            out.exceptions(std::ios::badbit | std::ios::failbit);
            out.open(temporary, std::ios::binary | std::ios::trunc);
            out << "{\n  ";
            writeString(out, rootKey);
            out << ": ";
            writePath(out, m_discoveryRoot);
            out << ",\n  \"libraryPaths\": [";
            for (auto it = m_libraryPaths.begin(); it != m_libraryPaths.end(); ++it) {
                if (it != m_libraryPaths.begin()) out << ", ";
                writePath(out, *it);
            }
            out << "],\n  \"mounts\": [";
            for (auto it = m_settings.begin(); it != m_settings.end(); ++it) {
                if (it != m_settings.begin()) out << ',';
                const auto& [id, setting] = *it;
                out << "\n    {\"id\": ";
                writeString(out, id);
                out << ", \"enabled\": " << (setting.enabled ? "true" : "false");
                if (!setting.path.empty()) {
                    out << ", \"path\": ";
                    writePath(out, setting.path);
                }
                out << '}';
            }
            out << "\n  ]\n}\n";
            out.close();
            fs::rename(temporary, file);
        } catch (...) {
            std::error_code ec;
            fs::remove(temporary, ec);
            throw;
        }
    }

    void GameMountRegistry::setOverridePath(std::string id, fs::path path) {
        if (!validId(id)) throw std::invalid_argument("invalid game mount ID");
        std::lock_guard lock(m_mutex);
        m_settings[std::move(id)].path = std::move(path);
    }

    std::vector<std::string> GameMountRegistry::applyConfig(int priority) {
        std::lock_guard lock(m_mutex);
        std::vector<std::string> unavailable;
        for (auto& [id, entry] : m_entries) {
            if (m_settings.at(id).enabled || entry.required) {
                if (!activate(id, entry, priority)) unavailable.push_back(id);
            } else {
                deactivate(id, entry);
            }
        }
        for (const auto& id : m_requiredIds) {
            if (m_entries.find(id) == m_entries.end()) unavailable.push_back(id);
        }
        return unavailable;
    }
}
