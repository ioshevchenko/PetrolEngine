#ifndef PETROLENGINE_SCRIPTCALLBACK_HPP
#define PETROLENGINE_SCRIPTCALLBACK_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace scripting {

    class ScriptCallbackRegistry;

    template <typename Signature>
    class ScriptCallback;

    // Owns every script callback that outlives the script call which created it.
    //
    // A consumer (static binding map, C++ subsystem) stores only a ScriptCallback handle,
    // never a backend-specific callable. The registry owns the real callable, so invalidating
    // it before the script state dies destroys every script reference in one place; handles
    // left behind simply become invalid no-ops instead of unref'ing a dead script state.
    //
    // The registry is owned by the script backend host (as a shared_ptr) and reachable from
    // bindings through backend-installed state metadata. It is not a process-wide static:
    // it must die with its host.
    class ScriptCallbackRegistry : public std::enable_shared_from_this<ScriptCallbackRegistry> {
    public:
        ScriptCallbackRegistry() = default;
        ~ScriptCallbackRegistry() = default;

        ScriptCallbackRegistry(const ScriptCallbackRegistry&) = delete;
        ScriptCallbackRegistry& operator=(const ScriptCallbackRegistry&) = delete;

        // Takes ownership of `fn`. The returned handle stays valid until invalidateAll(),
        // registry destruction, or until every copy of the handle is destroyed.
        template <typename Signature>
        ScriptCallback<Signature> own(std::function<Signature> fn);

        // Drops one entry. Called when the last handle copy dies; safe to call twice.
        void release(uint64_t id);

        // Destroys every owned callable. Call before the script state is torn down or
        // replaced; existing handles become invalid no-ops.
        void invalidateAll();

        [[nodiscard]] bool empty() const;
        [[nodiscard]] std::size_t size() const;

    private:
        uint64_t m_nextId = 1;
        std::unordered_map<uint64_t, std::shared_ptr<const void>> m_entries;
    };

    // Type-erased handle to a registry-owned callable with a fixed C++ signature.
    //
    // The signature is the C++ side of the callback (e.g. void(float, float) for a mouse
    // move handler). The backend wrapper is created where the backend callable is still
    // visible (a binding), so no backend types leak into consumers.
    //
    // Copyable: all copies share one registry entry; the entry is released when the last
    // copy dies. Calling an invalid/expired handle is a no-op.
    template <typename Signature>
    class ScriptCallback {
        using Fn = std::function<Signature>;

        struct Slot {
            std::weak_ptr<ScriptCallbackRegistry> registry;
            uint64_t id = 0;
            std::weak_ptr<const Fn> fn;
            ~Slot();
        };

    public:
        ScriptCallback() = default;
        ~ScriptCallback() = default;
        ScriptCallback(const ScriptCallback&) = default;
        ScriptCallback& operator=(const ScriptCallback&) = default;
        ScriptCallback(ScriptCallback&&) noexcept = default;
        ScriptCallback& operator=(ScriptCallback&&) noexcept = default;

        [[nodiscard]] bool valid() const { return m_slot && !m_slot->fn.expired(); }

        // Drops this handle's reference to the entry. Other copies stay valid.
        void reset() { m_slot.reset(); }

        template <typename... Args>
        decltype(auto) operator()(Args&&... args) const {
            using Result = std::invoke_result_t<Fn, Args...>;
            if (m_slot) {
                if (auto fn = m_slot->fn.lock()) return (*fn)(std::forward<Args>(args)...);
            }
            // Invalid handle: void stays void, value signatures return a default value so
            // callers such as the GUI animation ticker can keep treating it as "finished".
            if constexpr (!std::is_void_v<Result>) return Result{};
        }

    private:
        friend class ScriptCallbackRegistry;
        explicit ScriptCallback(std::shared_ptr<Slot> slot) : m_slot(std::move(slot)) {}

        std::shared_ptr<Slot> m_slot;
    };

    template <typename Signature>
    ScriptCallback<Signature> ScriptCallbackRegistry::own(std::function<Signature> fn) {
        const uint64_t id = m_nextId++;
        auto entry = std::make_shared<const std::function<Signature>>(std::move(fn));

        auto slot = std::make_shared<typename ScriptCallback<Signature>::Slot>();
        slot->registry = weak_from_this();
        slot->id = id;
        slot->fn = entry;

        m_entries.emplace(id, entry);
        return ScriptCallback<Signature>(std::move(slot));
    }

    template <typename Signature>
    ScriptCallback<Signature>::Slot::~Slot() {
        if (auto registry = this->registry.lock()) registry->release(id);
    }

} // namespace scripting

#endif // PETROLENGINE_SCRIPTCALLBACK_HPP
