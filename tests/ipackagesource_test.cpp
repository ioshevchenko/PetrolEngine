#include "test_main.hpp"
#include "core/Package/IPackageSource.hpp"
using namespace core::package;

namespace {
struct StubSource : IPackageSource {
    PackageFormat format() const override { return PackageFormat::Bundle; }
    bool exists(uint64_t, uint64_t) const override { return true; }
    bool has(uint64_t, uint64_t) const override { return true; }
    std::optional<AssetData> read(uint64_t, uint64_t) override { return std::nullopt; }
    std::vector<AssetRef> findByExtension(uint64_t) const override { return {}; }
    void load(uint64_t) override {}
    void unload(uint64_t) override {}
    bool loaded(uint64_t) const override { return false; }
    bool package_exists(uint64_t) const override { return false; }
};
}

TEST_CASE(ipackagesource_is_usable_polymorphically) {
    StubSource s;
    IPackageSource& iface = s;
    CHECK(iface.exists(1, 2));
    CHECK(!iface.read(1, 2).has_value());
    CHECK_EQ(iface.findByExtension(3).size(), size_t(0));
}
