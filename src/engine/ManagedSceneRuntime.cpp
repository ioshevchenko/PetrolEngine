#include "ManagedSceneRuntime.hpp"

namespace core {
    ManagedSceneRuntimeRegistry& managedSceneRuntime() {
        static auto* registry = new ManagedSceneRuntimeRegistry();
        return *registry;
    }
}
