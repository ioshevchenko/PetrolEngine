#pragma once
#include <unordered_map>
#include <unordered_set>

#include "Controller.hpp"
#include "InputLayout.hpp"
#include "SDL3/SDL_gamepad.h"

namespace input {
    // A permanent gamepad slot: the slot object exists from startup whether or not a pad is
    // plugged in, and connected() flips live as the physical device binds/unbinds. When bound it
    // exposes the button/axis names supplied by the active/injected InputLayout (default:
    // neutral SDL button names; an installed layout may provide aliases, numeric indexes, and
    // custom stick axis names). The button/axis name set is registered once at construction so
    // has_button/has_axis answer correctly even while empty.
    class GamepadController : public Controller {
        InputLayoutPtr m_layout;
        int m_slot = 0;                      // permanent slot index (0..N-1)
        SDL_Gamepad* m_pad = nullptr;        // bound device, or null when the slot is empty
        SDL_JoystickID m_id = 0;             // joystick id of the bound device (0 when empty)

        std::pmr::unordered_set<uint64_t> m_down;
        std::pmr::unordered_set<uint64_t> m_pressed;
        std::pmr::unordered_set<uint64_t> m_released;
        std::pmr::unordered_set<uint64_t> m_valid_buttons;
        std::unordered_map<uint64_t, std::string> m_hash_to_name;

        core::math::Vector3 m_axis1{0, 0, 0}; // left stick
        core::math::Vector3 m_axis2{0, 0, 0}; // right stick
        core::math::Vector3 m_pov{0, 0, 0};   // d-pad as a POV hat (x: -1 left/+1 right, y: -1 up/+1 down)
        uint64_t m_axis1_hash = 0;
        uint64_t m_axis2_hash = 0;
        uint64_t m_pov_hash = 0;

        void registerButton(const std::string& name);
        void setButton(const std::string& name, bool isDown);

    public:
        // Build an empty permanent slot: registers the button/axis name set, starts disconnected.
        explicit GamepadController(int slot, InputLayoutPtr layout = nullptr);

        [[nodiscard]] int slot() const { return m_slot; }
        [[nodiscard]] SDL_JoystickID joystickId() const { return m_id; }
        [[nodiscard]] bool isEmpty() const { return m_pad == nullptr; }

        // Attach/detach the physical device. unbind() clears all transient input state and flips
        // connected() to false but keeps the slot object alive.
        void bind(SDL_Gamepad* pad, SDL_JoystickID id);
        void unbind();

        [[nodiscard]] int numButtons() const override { return m_layout->gamepad.buttonCount; }
        [[nodiscard]] int numAxes() const override { return m_layout->gamepad.axisCount; }
        [[nodiscard]] int deviceId() const override { return m_slot; }

        [[nodiscard]] bool down(uint64_t b) const override { return m_down.contains(b); }
        [[nodiscard]] bool pressed(uint64_t b) const override { return m_pressed.contains(b); }
        [[nodiscard]] bool released(uint64_t b) const override { return m_released.contains(b); }
        [[nodiscard]] float button(uint64_t b) const override { return down(b) ? 1.f : 0.f; }
        [[nodiscard]] bool anyPressed() const override { return !m_pressed.empty(); }
        [[nodiscard]] bool anyReleased() const override { return !m_released.empty(); }
        [[nodiscard]] bool anyDown() const override { return !m_down.empty(); }
        [[nodiscard]] std::vector<uint64_t> downHashes() const override { return {m_down.begin(), m_down.end()}; }
        [[nodiscard]] std::vector<uint64_t> pressedHashes() const override { return {m_pressed.begin(), m_pressed.end()}; }
        [[nodiscard]] std::vector<uint64_t> releasedHashes() const override { return {m_released.begin(), m_released.end()}; }
        [[nodiscard]] bool hasButton(uint64_t b) const override { return m_valid_buttons.contains(b); }
        [[nodiscard]] bool hasAxis(uint64_t a) const override {
            return a == m_axis1_hash || a == m_axis2_hash || a == m_pov_hash;
        }
        [[nodiscard]] core::math::Vector3 axis(uint64_t hash) const override;
        [[nodiscard]] std::string buttonNameStr(uint64_t hash) const override;

        // The slot object always exists (permanent), so it is always "alive"; whether a pad is
        // plugged in is reported by connected(), not alive().
        bool alive() override { return true; }
        void handleEvent(const SDL_Event& e) override;
        void endFrame() override { m_pressed.clear(); m_released.clear(); }
    };
}
