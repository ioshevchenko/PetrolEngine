#include "ScriptCallback.hpp"

namespace scripting {

    void ScriptCallbackRegistry::release(uint64_t id) {
        m_entries.erase(id);
    }

    void ScriptCallbackRegistry::invalidateAll() {
        // Clearing the map destroys every owned std::function, and with it every script
        // reference captured inside. Must run while the script state is still alive.
        m_entries.clear();
    }

    bool ScriptCallbackRegistry::empty() const {
        return m_entries.empty();
    }

    std::size_t ScriptCallbackRegistry::size() const {
        return m_entries.size();
    }

} // namespace scripting
