#include "ScriptUiBridge.hpp"

#include <atomic>

namespace core {
    namespace {
        std::atomic<ScriptUiBridge*> gScriptUiBridge{nullptr};
    }

    ScriptUiBridge* scriptUiBridge() {
        return gScriptUiBridge.load(std::memory_order_acquire);
    }

    void setScriptUiBridge(ScriptUiBridge* bridge) {
        gScriptUiBridge.store(bridge, std::memory_order_release);
    }
}
