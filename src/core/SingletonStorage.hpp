#pragma once

namespace core::detail {
    // Process-wide singleton slot table owned by PetrolEngine.Core.dll. Keeping the
    // storage out-of-line in the shared library gives every DLL/executable the same
    // pointer even when the template accessor is instantiated in each module.
    [[nodiscard]] void* singletonGet(const char* key) noexcept;
    void singletonSet(const char* key, void* value) noexcept;
}
