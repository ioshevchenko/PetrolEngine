#ifndef PETROLENGINE_TEXTUREMANAGER_HPP
#define PETROLENGINE_TEXTUREMANAGER_HPP
#include <unordered_map>

#include "RefCntAutoPtr.hpp"
#include "TextureView.h"
#include "core/AutoCreatedSingleton.hpp"
#include "core/Math/Vector3.hpp"

namespace render::manager {
    class TextureManager : public core::AutoCreatedSingleton<TextureManager> {
        std::unordered_map<std::string, Diligent::RefCntAutoPtr<Diligent::ITextureView>> m_texture_cache;
        std::unordered_map<std::string, core::math::Vector3> m_texture_size;

    public:
        void add(const std::string &path, Diligent::RefCntAutoPtr<Diligent::ITextureView> texture);

        Diligent::ITextureView* get(const std::string &path);
        const Diligent::ITextureView* get(const std::string &path) const;

        core::math::Vector3 getSize(const std::string &path);

        // Drops one cached texture (used when a resource provider's generation changes).
        bool remove(const std::string &path);

        void clear();
    };
}

#endif
