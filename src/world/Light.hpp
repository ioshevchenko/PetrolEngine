#ifndef PETROLENGINE_LIGHT_HPP
#define PETROLENGINE_LIGHT_HPP

#include "SceneNode.hpp"

namespace world {

    // A light source in a unit's object tree.
    //
    // In the original engine a Light IS an SceneNode — its constructor runs the SceneNode
    // constructor over the same memory, and the Light-specific part starts where the SceneNode
    // subobject ends. Game script treats lights accordingly: it calls name(), position(),
    // rotation() and set_position() on them just like any other node.
    //
    // This class carries the light's PARAMETERS only. Nothing here shades anything: the renderer
    // consumes these as its input, and how they are shaded (clustered/deferred, shadows, tone
    // mapping) is deliberately not decided by this type.
    class Light final : public SceneNode {
    public:
        // The kinds named by the original class's own property strings, which sit right after
        // its vtable in the binary: "directional|", "clipped_omni|", "ambient_cube|", "spot|".
        enum class Type { Omni, Directional, ClippedOmni, AmbientCube, Spot };

        using SceneNode::SceneNode;

        [[nodiscard]] Type type() const { return m_type; }
        void setType(const Type t) { m_type = t; }

        // Colour and multiplier are kept separate: the colour is normalized and the
        // multiplier scales it, so script can pulse a light without touching its hue.
        [[nodiscard]] const core::math::Vector3& color() const { return m_color; }
        void setColor(const core::math::Vector3& c) { m_color = c; }

        [[nodiscard]] float multiplier() const { return m_multiplier; }
        void setMultiplier(const float m) { m_multiplier = m; }

        [[nodiscard]] float specularMultiplier() const { return m_specularMultiplier; }
        void setSpecularMultiplier(const float m) { m_specularMultiplier = m; }

        [[nodiscard]] float nearRange() const { return m_nearRange; }
        void setNearRange(const float r) { m_nearRange = r; }

        [[nodiscard]] float farRange() const { return m_farRange; }
        void setFarRange(const float r) { m_farRange = r; }

        [[nodiscard]] float falloffExponent() const { return m_falloffExponent; }
        void setFalloffExponent(const float f) { m_falloffExponent = f; }

        // Spot cone, in degrees. start = fully lit inner cone, end = outer cutoff.
        [[nodiscard]] float spotAngleStart() const { return m_spotAngleStart; }
        void setSpotAngleStart(const float a) { m_spotAngleStart = a; }

        [[nodiscard]] float spotAngleEnd() const { return m_spotAngleEnd; }
        void setSpotAngleEnd(const float a) { m_spotAngleEnd = a; }

        // Distinct from SceneNode's enabled/visible flags: script switches lights on and off
        // through enable()/set_enable() while the node itself stays live in the tree.
        [[nodiscard]] bool enable() const { return m_enable; }
        void setEnable(const bool e) { m_enable = e; }

        [[nodiscard]] bool specular() const { return m_specular; }
        void setSpecular(const bool s) { m_specular = s; }

        [[nodiscard]] bool shadowCaster() const { return m_shadowCaster; }
        void setShadowCaster(const bool s) { m_shadowCaster = s; }

    private:
        Type m_type = Type::Omni;
        core::math::Vector3 m_color{1.f, 1.f, 1.f};
        float m_multiplier = 1.f;
        float m_specularMultiplier = 1.f;
        float m_nearRange = 0.f;
        float m_farRange = 1000.f;
        float m_falloffExponent = 1.f;
        float m_spotAngleStart = 0.f;
        float m_spotAngleEnd = 45.f;
        bool m_enable = true;
        bool m_specular = true;
        bool m_shadowCaster = false;
    };
}

#endif
