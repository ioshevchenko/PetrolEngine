#ifndef PETROLENGINE_LAUNCHARGUMENTS_HPP
#define PETROLENGINE_LAUNCHARGUMENTS_HPP

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <functional>

namespace core {

    enum class ParseResult {
        Continue,
        Exit
    };

    class LaunchArguments {
    public:
        using Handler = std::function<void(const std::string&)>;
        using FlagHandler = std::function<void()>;

        enum Flags : uint8_t {
            None      = 0,
            Hidden    = 1 << 0,
            ScriptArg = 1 << 1,
            ExitAfter = 1 << 2,
        };

    private:
        struct ArgInfo {
            std::string name;
            std::string altName;
            std::string valueName;
            std::string description;
            uint8_t flags;
            bool hasValue;
            Handler handler;
            FlagHandler flagHandler;
        };

        std::vector<ArgInfo> m_registered;
        std::unordered_map<std::string, size_t> m_lookup;
        std::unordered_map<std::string, std::string> m_values;
        std::vector<std::string> m_activeFlags;
        std::vector<std::string> m_raw;
        std::string m_appName = "default";

        void addLookup(const std::string& name, size_t index);

    public:
        void setAppName(const std::string& name) { m_appName = name; }

        // Registration rejects names/aliases already used by another argument; returns false
        // on collision without modifying existing handlers.
        bool registerArg(const std::string& name, const std::string& altName,
                         const std::string& valueName, const std::string& description,
                         Handler handler, uint8_t flags = None);

        bool registerFlag(const std::string& name, const std::string& altName,
                          const std::string& description,
                          FlagHandler handler = nullptr, uint8_t flags = None);

        [[nodiscard]] bool isNameRegistered(std::string_view name) const;
        [[nodiscard]] std::vector<std::string> registeredNames() const;

        ParseResult parse(int argc, char* argv[]);
        void printHelp() const;

        [[nodiscard]] bool hasFlag(const std::string& name) const;
        [[nodiscard]] std::string getValue(const std::string& name, const std::string& defaultValue = "") const;
        [[nodiscard]] const std::vector<std::string>& raw() const { return m_raw; }
    };
}

#endif
