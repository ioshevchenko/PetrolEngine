#include "LaunchArguments.hpp"

#include <algorithm>
#include <iostream>

namespace core {
    void LaunchArguments::addLookup(const std::string& name, size_t index) {
        if (!name.empty()) {
            m_lookup[name] = index;
        }
    }

    bool LaunchArguments::registerArg(const std::string& name, const std::string& altName,
                                       const std::string& valueName, const std::string& description,
                                       Handler handler, uint8_t flags) {
        if ((!name.empty() && m_lookup.contains(name)) ||
            (!altName.empty() && m_lookup.contains(altName)) ||
            (!name.empty() && !altName.empty() && name == altName)) {
            return false;
        }
        size_t index = m_registered.size();
        m_registered.push_back({ name, altName, valueName, description, flags, true, std::move(handler), nullptr });
        addLookup(name, index);
        addLookup(altName, index);
        return true;
    }

    bool LaunchArguments::registerFlag(const std::string& name, const std::string& altName,
                                        const std::string& description,
                                        FlagHandler handler, uint8_t flags) {
        if ((!name.empty() && m_lookup.contains(name)) ||
            (!altName.empty() && m_lookup.contains(altName)) ||
            (!name.empty() && !altName.empty() && name == altName)) {
            return false;
        }
        size_t index = m_registered.size();
        m_registered.push_back({ name, altName, "", description, flags, false, nullptr, std::move(handler) });
        addLookup(name, index);
        addLookup(altName, index);
        return true;
    }

    bool LaunchArguments::isNameRegistered(std::string_view name) const {
        return !name.empty() && m_lookup.find(std::string(name)) != m_lookup.end();
    }

    std::vector<std::string> LaunchArguments::registeredNames() const {
        std::vector<std::string> names;
        names.reserve(m_lookup.size());
        for (const auto& [name, index] : m_lookup) {
            (void)index;
            names.push_back(name);
        }
        return names;
    }

    ParseResult LaunchArguments::parse(int argc, char* argv[]) {
        for (int i = 0; i < argc; i++) {
            m_raw.emplace_back(argv[i]);
        }

        bool shouldExit = false;

        for (int i = 1; i < argc; i++) {
            std::string arg = argv[i];

            if (!arg.starts_with("-")) {
                continue;
            }

            // Strip leading dashes
            std::string key = arg;
            while (!key.empty() && key[0] == '-') {
                key.erase(0, 1);
            }

            if (key.empty()) continue;

            // --help / -h
            if (key == "help" || key == "h") {
                printHelp();
                return ParseResult::Exit;
            }

            bool hasInlineValue = false;
            std::string inlineValue;
            if (const auto eq = key.find('='); eq != std::string::npos) {
                inlineValue = key.substr(eq + 1);
                key.erase(eq);
                hasInlineValue = true;
            }
            if (key.empty()) {
                std::cerr << "Unknown argument: " << arg << "\n";
                continue;
            }

            auto it = m_lookup.find(key);
            if (it == m_lookup.end()) {
                std::cerr << "Unknown argument: " << arg << "\n";
                continue;
            }

            auto& info = m_registered[it->second];

            if (info.hasValue) {
                std::string value;
                if (hasInlineValue) {
                    if (inlineValue.empty()) {
                        std::cerr << "Missing value for: " << arg << "\n";
                        continue;
                    }
                    value = std::move(inlineValue);
                } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                    value = argv[++i];
                } else {
                    std::cerr << "Missing value for: " << arg << "\n";
                    continue;
                }
                // Store under BOTH name and altName so getValue() resolves either form
                // (an arg registered with an empty primary name, e.g. --assets, would
                // otherwise land under m_values[""] and be unretrievable).
                if (!info.name.empty())    m_values[info.name] = value;
                if (!info.altName.empty()) m_values[info.altName] = value;
                if (info.handler) info.handler(value);
            } else {
                if (hasInlineValue) {
                    std::cerr << "Unexpected value for: " << arg << "\n";
                    continue;
                }
                m_activeFlags.push_back(info.name.empty() ? info.altName : info.name);
                if (info.flagHandler) info.flagHandler();
            }

            if (info.flags & ExitAfter) {
                shouldExit = true;
            }
        }

        return shouldExit ? ParseResult::Exit : ParseResult::Continue;
    }

    void LaunchArguments::printHelp() const {
        std::cout << "Usage: " << m_appName << " [OPTIONS]\n";

        std::cout << "    -h  --help\n";
        std::cout << "        Display this help and exit.\n";

        for (const auto& info : m_registered) {
            if (info.flags & Hidden) continue;

            std::string line = "    ";
            if (!info.name.empty()) {
                line += "-" + info.name;
                if (!info.altName.empty()) {
                    line += "  --" + info.altName;
                }
            } else if (!info.altName.empty()) {
                line += "--" + info.altName;
            }

            if (!info.valueName.empty()) {
                line += " " + info.valueName;
            }

            std::cout << line << "\n";
            std::cout << "        " << info.description << "\n";
        }
    }

    bool LaunchArguments::hasFlag(const std::string& name) const {
        return std::find(m_activeFlags.begin(), m_activeFlags.end(), name) != m_activeFlags.end();
    }

    std::string LaunchArguments::getValue(const std::string& name, const std::string& defaultValue) const {
        auto it = m_values.find(name);
        return it != m_values.end() ? it->second : defaultValue;
    }
}
