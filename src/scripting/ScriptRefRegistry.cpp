#include "ScriptRefRegistry.hpp"

#include <exception>
#include <iostream>
#include <utility>

namespace scripting {

    ScriptRefRegistry::~ScriptRefRegistry() {
        clearAll();
    }

    void ScriptRefRegistry::add(std::string name, Cleanup cleanup) {
        for (auto& [existingName, existingCleanup] : m_cleanups) {
            if (existingName == name) {
                existingCleanup = std::move(cleanup);
                return;
            }
        }
        m_cleanups.emplace_back(std::move(name), std::move(cleanup));
    }

    void ScriptRefRegistry::remove(const std::string& name) {
        for (auto it = m_cleanups.begin(); it != m_cleanups.end(); ++it) {
            if (it->first == name) {
                m_cleanups.erase(it);
                return;
            }
        }
    }

    void ScriptRefRegistry::clearAll() {
        // Detach the list before invoking anything: a cleanup may register a new cleanup,
        // and that must not invalidate the iteration below.
        auto cleanups = std::move(m_cleanups);
        m_cleanups.clear();

        for (auto& [name, cleanup] : cleanups) {
            if (!cleanup) continue;
            try {
                cleanup();
            } catch (const std::exception& e) {
                std::cerr << "[ScriptRefRegistry] cleanup '" << name << "' failed: "
                          << e.what() << std::endl;
            } catch (...) {
                std::cerr << "[ScriptRefRegistry] cleanup '" << name
                          << "' failed: unknown exception" << std::endl;
            }
        }
    }

    bool ScriptRefRegistry::empty() const {
        return m_cleanups.empty();
    }

    std::size_t ScriptRefRegistry::size() const {
        return m_cleanups.size();
    }

} // namespace scripting
