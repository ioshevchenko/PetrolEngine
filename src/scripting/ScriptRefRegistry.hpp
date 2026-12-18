#ifndef PETROLENGINE_SCRIPTREFREGISTRY_HPP
#define PETROLENGINE_SCRIPTREFREGISTRY_HPP

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace scripting {

    // Language-neutral list of callbacks that release C++-held script references.
    // Owned by the script backend and declared after its VM state, so it is destroyed
    // before that state: clearAll() runs while the state is still alive.
    class ScriptRefRegistry {
    public:
        using Cleanup = std::function<void()>;

        ScriptRefRegistry() = default;
        ~ScriptRefRegistry();

        ScriptRefRegistry(const ScriptRefRegistry&) = delete;
        ScriptRefRegistry& operator=(const ScriptRefRegistry&) = delete;

        // Re-registering the same name replaces the callback in place (order unchanged).
        void add(std::string name, Cleanup cleanup);
        void remove(const std::string& name);

        // Invokes every cleanup in registration order and empties the list. The list is
        // detached first, so a cleanup may safely add a new one during clearAll().
        void clearAll();

        [[nodiscard]] bool empty() const;
        [[nodiscard]] std::size_t size() const;

    private:
        std::vector<std::pair<std::string, Cleanup>> m_cleanups;
    };

} // namespace scripting

#endif // PETROLENGINE_SCRIPTREFREGISTRY_HPP
