#include "TextureManager.hpp"

#include "BasicMath.hpp"

namespace render::manager {
    void TextureManager::add(const std::string &path, Diligent::RefCntAutoPtr<Diligent::ITextureView> texture) {
        if (!texture) return;
        const auto texInfo = texture->GetTexture()->GetDesc();
        m_texture_cache.insert_or_assign(path, texture);
        m_texture_size.insert_or_assign(path, core::math::Vector3(static_cast<float>(texInfo.Width), static_cast<float>(texInfo.Height), 0));
    }

    Diligent::ITextureView* TextureManager::get(const std::string &path) {
        const auto it = m_texture_cache.find(path);
        return it != m_texture_cache.end() ? it->second.RawPtr() : nullptr;
    }

    const Diligent::ITextureView* TextureManager::get(const std::string &path) const {
        const auto it = m_texture_cache.find(path);
        return it != m_texture_cache.end() ? it->second.RawPtr() : nullptr;
    }

    core::math::Vector3 TextureManager::getSize(const std::string &path) {
        const auto it = m_texture_size.find(path);
        return it != m_texture_size.end() ? it->second : core::math::Vector3(0.0f, 0.0f, 0.0f);
    }

    bool TextureManager::remove(const std::string &path) {
        const bool removed = m_texture_cache.erase(path) != 0;
        m_texture_size.erase(path);
        return removed;
    }

    void TextureManager::clear() {
        m_texture_cache.clear();
        m_texture_size.clear();
    }
}
