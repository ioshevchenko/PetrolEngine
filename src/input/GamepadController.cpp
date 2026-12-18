#include "GamepadController.hpp"

#include <utility>

#include "core/Math/Hash64.hpp"

namespace input {
    static constexpr float kStickMax = 32767.0f;
    static constexpr float kTriggerOn = 0.5f; // analog trigger digital threshold

    static bool dpadDelta(int b, float& x, float& y) {
        switch (b) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP:    x = 0; y = -1; return true;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  x = 0; y = 1;  return true;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  x = -1; y = 0; return true;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: x = 1; y = 0;  return true;
            default: return false;
        }
    }

    GamepadController::GamepadController(int slot, InputLayoutPtr layout)
        : Controller((layout ? layout : activeInputLayout())->gamepad.type, false)
        , m_layout(layout ? std::move(layout) : activeInputLayout())
        , m_slot(slot) {
        const auto& gp = m_layout->gamepad;
        for (const auto& m : gp.buttons) {
            if (!m.name.empty()) registerButton(m.name);
            if (!m.alternateName.empty()) registerButton(m.alternateName);
            if (!m.indexAlias.empty()) registerButton(m.indexAlias);
        }
        const auto registerTrigger = [this](const GamepadTriggerLayout& trigger) {
            if (!trigger.name.empty()) registerButton(trigger.name);
            if (!trigger.indexAlias.empty()) registerButton(trigger.indexAlias);
        };
        registerTrigger(gp.leftTrigger);
        registerTrigger(gp.rightTrigger);

        m_axis1_hash = core::math::Hash64::hashString(gp.leftStickAxis, 0);
        m_axis2_hash = core::math::Hash64::hashString(gp.rightStickAxis, 0);
        m_pov_hash   = core::math::Hash64::hashString(gp.povAxis, 0);
    }

    void GamepadController::bind(SDL_Gamepad* pad, SDL_JoystickID id) {
        m_pad = pad;
        m_id = id;
        setConnected(true);
    }

    void GamepadController::unbind() {
        if (m_pad) { SDL_CloseGamepad(m_pad); m_pad = nullptr; }
        m_id = 0;
        setConnected(false);
        // Drop any held state so the now-empty slot reports nothing pressed.
        m_down.clear();
        m_pressed.clear();
        m_released.clear();
        m_axis1 = {0, 0, 0};
        m_axis2 = {0, 0, 0};
        m_pov   = {0, 0, 0};
    }

    void GamepadController::registerButton(const std::string& name) {
        auto h = core::math::Hash64::hashString(name, 0);
        m_valid_buttons.insert(h);
        m_hash_to_name[h] = name;
    }

    void GamepadController::setButton(const std::string& name, bool isDown) {
        auto h = core::math::Hash64::hashString(name, 0);
        if (isDown) {
            if (!m_down.contains(h)) m_pressed.insert(h);
            m_down.insert(h);
        } else {
            if (m_down.contains(h)) m_released.insert(h);
            m_down.erase(h);
        }
    }

    core::math::Vector3 GamepadController::axis(uint64_t hash) const {
        if (hash == m_axis1_hash) return m_axis1;
        if (hash == m_axis2_hash) return m_axis2;
        if (hash == m_pov_hash)   return m_pov;
        return {0, 0, 0};
    }

    std::string GamepadController::buttonNameStr(uint64_t hash) const {
        auto it = m_hash_to_name.find(hash);
        return it != m_hash_to_name.end() ? it->second : "";
    }

    void GamepadController::handleEvent(const SDL_Event& e) {
        if (!m_pad) return; // empty slot ignores all input
        const auto& gp = m_layout->gamepad;
        switch (e.type) {
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                if (e.gbutton.which != m_id) break;
                const bool isDown = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                const int btn = e.gbutton.button;
                float dx, dy;
                if (dpadDelta(btn, dx, dy)) {
                    if (dx != 0) m_pov.x = isDown ? dx : 0;
                    if (dy != 0) m_pov.y = isDown ? dy : 0;
                }
                for (const auto& m : gp.buttons) {
                    if (m.sdlButton != btn) continue;
                    if (!m.name.empty()) setButton(m.name, isDown);
                    if (!m.alternateName.empty()) setButton(m.alternateName, isDown);
                    if (!m.indexAlias.empty()) setButton(m.indexAlias, isDown);
                    break;
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                if (e.gaxis.which != m_id) break;
                const float v = e.gaxis.value / kStickMax;
                const auto setTrigger = [this, v](const GamepadTriggerLayout& trigger) {
                    if (trigger.sdlAxis < 0) return;
                    const bool isDown = v > kTriggerOn;
                    if (!trigger.name.empty()) setButton(trigger.name, isDown);
                    if (!trigger.indexAlias.empty()) setButton(trigger.indexAlias, isDown);
                };
                switch (e.gaxis.axis) {
                    case SDL_GAMEPAD_AXIS_LEFTX:  m_axis1.x = v; break;
                    case SDL_GAMEPAD_AXIS_LEFTY:  m_axis1.y = v; break;
                    case SDL_GAMEPAD_AXIS_RIGHTX: m_axis2.x = v; break;
                    case SDL_GAMEPAD_AXIS_RIGHTY: m_axis2.y = v; break;
                    default:
                        if (gp.leftTrigger.sdlAxis >= 0 &&
                            e.gaxis.axis == gp.leftTrigger.sdlAxis) {
                            setTrigger(gp.leftTrigger);
                        } else if (gp.rightTrigger.sdlAxis >= 0 &&
                                   e.gaxis.axis == gp.rightTrigger.sdlAxis) {
                            setTrigger(gp.rightTrigger);
                        }
                        break;
                }
                break;
            }
            default: break;
        }
    }
}
