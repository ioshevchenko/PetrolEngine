#include "VirtualController.hpp"

#include <cstdio>

namespace input {
    bool VirtualController::connected() const {
        return true;
    }

    bool VirtualController::alive() const {
        return true;
    }

    int VirtualController::numButtons() const {
        return m_buttons.size();
    }

    int VirtualController::numAxes() const {
        return static_cast<int>(m_declaredAxes.size());
    }

    bool VirtualController::hasAxis() const {
        return !m_declaredAxes.empty() || !m_axes.empty();
    }

    bool VirtualController::hasAxis(uint64_t hash) const {
        for (auto h : m_declaredAxes) if (h == hash) return true;
        for (auto& m : m_axes) if (m.m_destAxis == hash) return true;
        return false;
    }

    core::math::Vector3 VirtualController::axis(uint64_t hash) const {
        auto comp = [](const core::math::Vector3& v, int i) {
            return i == 0 ? v.x : i == 1 ? v.y : v.z;
        };
        auto addComp = [](core::math::Vector3& v, int i, float val) {
            if (i <= 0) v.x += val; else if (i == 1) v.y += val; else v.z += val;
        };
        core::math::Vector3 r{0, 0, 0};
        for (auto& m : m_axes) {
            if (m.m_destAxis != hash) continue;
            if (m.m_srcIsButton) {
                // Button contributes 0/1, remapped into [destMin,destMax] on its component.
                const float b = std::visit([&](auto c) { return c->button(m.m_srcInput); }, m.m_src);
                addComp(r, m.m_destComponent, m.m_destMin + (m.m_destMax - m.m_destMin) * b);
            } else {
                const core::math::Vector3 sa =
                    std::visit([&](auto c) { return c->axis(m.m_srcInput); }, m.m_src);
                if (m.m_srcComponent < 0 && m.m_destComponent < 0) {
                    // Full axis passthrough (mouse -> look): sensitivity is applied later in Lua.
                    r.x += sa.x; r.y += sa.y; r.z += sa.z;
                } else {
                    const float sv = comp(sa, m.m_srcComponent < 0 ? 0 : m.m_srcComponent);
                    const float t = (m.m_srcMax != m.m_srcMin)
                                        ? (sv - m.m_srcMin) / (m.m_srcMax - m.m_srcMin) : sv;
                    addComp(r, m.m_destComponent, m.m_destMin + (m.m_destMax - m.m_destMin) * t);
                }
            }
        }
        return r;
    }

    bool VirtualController::hasButton(uint64_t hash) const {
        for (auto& m : m_buttons)
            if (m.m_virtual_button == hash) return true;
        return false;
    }

    bool VirtualController::down(const uint64_t hash) const {
        for (auto &m: m_buttons) {
            if (m.m_virtual_button != hash) continue;

            const bool result = std::visit([&](auto ctrl) {
                return ctrl->down(m.m_button);
            }, m.m_controller);

            if (result) return true;
        }
        return false;
    }

    bool VirtualController::pressed(const uint64_t hash) const {
        for (auto &m: m_buttons) {
            if (m.m_virtual_button != hash) continue;

            const bool result = std::visit([&](auto ctrl) {
                return ctrl->pressed(m.m_button);
            }, m.m_controller);

            if (result) return true;
        }
        return false;
    }

    bool VirtualController::released(const uint64_t hash) const {
        for (auto &m: m_buttons) {
            if (m.m_virtual_button != hash) continue;

            const bool result = std::visit([&](auto ctrl) {
                return ctrl->released(m.m_button);
            }, m.m_controller);

            if (result) return true;
        }
        return false;
    }

    bool VirtualController::touch() const {
        return false;
    }

    bool VirtualController::touchPressed() const {
        return false;
    }

    bool VirtualController::touchReleased() const {
        return false;
    }

    float VirtualController::button(const uint64_t hash) const {
        for (auto &m: m_buttons) {
            if (m.m_virtual_button != hash) continue;

            const auto result = std::visit([&](auto ctrl) {
                return ctrl->button(m.m_button);
            }, m.m_controller);

            if (result) return result;
        }
        return 0.0f;
    }

    bool VirtualController::anyPressed() const {
        for (auto &m: m_buttons) {
            const bool result = std::visit([&](auto ctrl) {
                return ctrl->anyPressed();
            }, m.m_controller);

            if (result) return true;
        }
        return false;
    }

    std::vector<uint64_t> VirtualController::downHashes() const {
        std::vector<uint64_t> out;
        for (auto &m : m_buttons)
            if (std::visit([&](auto ctrl) { return ctrl->down(m.m_button); }, m.m_controller))
                out.push_back(m.m_virtual_button);
        return out;
    }

    std::vector<uint64_t> VirtualController::pressedHashes() const {
        std::vector<uint64_t> out;
        for (auto &m : m_buttons)
            if (std::visit([&](auto ctrl) { return ctrl->pressed(m.m_button); }, m.m_controller))
                out.push_back(m.m_virtual_button);
        return out;
    }

    std::vector<uint64_t> VirtualController::releasedHashes() const {
        std::vector<uint64_t> out;
        for (auto &m : m_buttons)
            if (std::visit([&](auto ctrl) { return ctrl->released(m.m_button); }, m.m_controller))
                out.push_back(m.m_virtual_button);
        return out;
    }

    int VirtualController::addTrigger() {
        static int id = 0;
        return ++id;
    }

    int VirtualController::addReleaseTrigger() {
        static int id = 10000;
        return ++id;
    }

    int VirtualController::addAxisTrigger() {
        static int id = 20000;
        return ++id;
    }
}
