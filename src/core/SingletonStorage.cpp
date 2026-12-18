#include "SingletonStorage.hpp"

#include <map>
#include <mutex>
#include <string>

namespace core::detail {

    namespace {
        std::mutex& singletonMutex() {
            static std::mutex mutex;
            return mutex;
        }

        std::map<std::string, void*, std::less<>>& singletonSlots() {
            static std::map<std::string, void*, std::less<>> slots;
            return slots;
        }
    }

    void* singletonGet(const char* key) noexcept {
        if (!key) return nullptr;
        std::lock_guard lock(singletonMutex());
        auto& slots = singletonSlots();
        const auto found = slots.find(key);
        return found == slots.end() ? nullptr : found->second;
    }

    void singletonSet(const char* key, void* value) noexcept {
        if (!key) return;
        std::lock_guard lock(singletonMutex());
        auto& slots = singletonSlots();
        if (value) slots.insert_or_assign(key, value);
        else slots.erase(key);
    }

} // namespace core::detail
