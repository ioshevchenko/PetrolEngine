#ifndef PETROLENGINE_IPACKAGESOURCE_HPP
#define PETROLENGINE_IPACKAGESOURCE_HPP
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace core::package {

    // The bytes of one asset, plus whoever owns them.
    //
    // A bundle shares ownership of its mapping without copying the bytes.
    // A crate shares ownership of the buffer containing the unpacked bytes.
    //
    // Behaves like a span (converts to one, has data/size/empty/begin/end), so callers
    // that just parse the bytes and drop them need no ceremony.
    class AssetData {
    public:
        AssetData() = default;
        explicit AssetData(std::span<const uint8_t> view,
                           std::shared_ptr<const void> owner = nullptr)
            : m_view(view), m_owner(std::move(owner)) {}

        [[nodiscard]] const uint8_t* data() const { return m_view.data(); }
        [[nodiscard]] std::size_t size() const { return m_view.size(); }
        [[nodiscard]] bool empty() const { return m_view.empty(); }
        [[nodiscard]] std::span<const uint8_t> bytes() const { return m_view; }
        operator std::span<const uint8_t>() const { return m_view; }  // NOLINT(*-explicit-*)

        [[nodiscard]] auto begin() const { return m_view.begin(); }
        [[nodiscard]] auto end() const { return m_view.end(); }
        const uint8_t& operator[](std::size_t i) const { return m_view[i]; }

    private:
        std::span<const uint8_t> m_view;
        std::shared_ptr<const void> m_owner;  // null for a view with externally managed lifetime
    };

    // Format-neutral catalog record (replaces bundle-specific FileEntry in the
    // engine-facing API).
    struct AssetRef {
        uint64_t path_hash;
        uint64_t ext_hash;
        uint32_t language;
    };

    enum class PackageFormat { Bundle, Crate, Directory, Composite };

    // The seam between "a package format" and the engine. All keys are raw
    // Hash64 idstrings (little-endian on disk); no byte-swapping here.
    // Calls on the same live source may run concurrently. Implementations serialize
    // access to mutable package state and caches internally.
    class IPackageSource {
    public:
        virtual ~IPackageSource() = default;

        [[nodiscard]] virtual PackageFormat format() const = 0;

        // In the package catalog at all (bundle: in bundle_db; crate: in table).
        [[nodiscard]] virtual bool exists(uint64_t path_hash, uint64_t ext_hash) const = 0;
        // Readable now (bundle: in a loaded bundle; crate: always == exists).
        [[nodiscard]] virtual bool has(uint64_t path_hash, uint64_t ext_hash) const = 0;
        // nullopt if absent or unreadable. The returned AssetData keeps its bytes valid
        // through unload() and source destruction. Keep it alive while decoding its
        // span on a worker.
        [[nodiscard]] virtual std::optional<AssetData>
            read(uint64_t path_hash, uint64_t ext_hash) = 0;
        [[nodiscard]] virtual std::vector<AssetRef> findByExtension(uint64_t ext_hash) const = 0;

        // Package lifecycle (bundle opens/closes a package file; crate is a no-op).
        virtual void load(uint64_t package_hash) = 0;
        virtual void unload(uint64_t package_hash) = 0;
        [[nodiscard]] virtual bool loaded(uint64_t package_hash) const = 0;
        [[nodiscard]] virtual bool package_exists(uint64_t package_hash) const = 0;
    };

}
#endif
