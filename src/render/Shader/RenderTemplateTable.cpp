#include "RenderTemplateTable.hpp"

#include <atomic>

#include "core/Math/Hash64.hpp"

namespace render::shader {

namespace {
std::atomic<ExternalRenderTemplateDecoder> externalDecoder{nullptr};
}

void RenderTemplateTable::add(RenderTemplate tmpl) {
    const uint64_t hash = core::math::Hash64::hashString(tmpl.fullName, 0);
    m_templates.emplace(hash, std::move(tmpl));
}

const RenderTemplate* RenderTemplateTable::find(uint64_t nameHash) const {
    auto it = m_templates.find(nameHash);
    return it != m_templates.end() ? &it->second : nullptr;
}

const RenderTemplate* RenderTemplateTable::find(const std::string& name) const {
    return find(core::math::Hash64::hashString(name, 0));
}

ExternalRenderTemplateDecoder registerExternalRenderTemplateDecoder(ExternalRenderTemplateDecoder decoder) {
    return externalDecoder.exchange(decoder);
}

bool decodeRenderTemplateData(std::span<const uint8_t> data, RenderTemplateTable& out) {
    if (const auto decoder = externalDecoder.load())
        return decoder(data, out);
    return false;
}

} // namespace render::shader
