#ifndef PETROLENGINE_KEYBOARDCONTROLLER_HPP
#define PETROLENGINE_KEYBOARDCONTROLLER_HPP
#include <unordered_map>
#include <unordered_set>

#include "Controller.hpp"
#include "InputLayout.hpp"
#include "SDL3/SDL_scancode.h"

namespace input {
    class KeyboardController : public Controller {
        InputLayoutPtr m_layout;
        std::pmr::unordered_set<uint64_t> m_down;
        std::pmr::unordered_set<uint64_t> m_pressed;
        std::pmr::unordered_set<uint64_t> m_released;
        std::pmr::unordered_set<uint64_t> m_valid_buttons;
        std::unordered_map<uint64_t, std::string> m_hash_to_name;
        // Last KEY_DOWN time (ms) per key, for the remote-desktop hold latch in down().
        std::unordered_map<uint64_t, uint64_t> m_last_down_ms;
        uint64_t m_scancode_to_hash[SDL_SCANCODE_COUNT] = {};
        int m_key_count = 0;

    public:
        KeyboardController(const std::string &type, bool connected, InputLayoutPtr layout = nullptr);

        [[nodiscard]] int numButtons() const override;

        [[nodiscard]] int numAxes() const override;

        [[nodiscard]] int deviceId() const override;

        [[nodiscard]] bool down(uint64_t button) const override;

        [[nodiscard]] bool pressed(uint64_t button) const override;

        [[nodiscard]] bool released(uint64_t button) const override;

        [[nodiscard]] float button(uint64_t button) const override;

        [[nodiscard]] bool anyPressed() const override;

        [[nodiscard]] bool anyReleased() const override;

        [[nodiscard]] bool anyDown() const override;

        [[nodiscard]] std::vector<uint64_t> downHashes() const override { return {m_down.begin(), m_down.end()}; }
        [[nodiscard]] std::vector<uint64_t> pressedHashes() const override { return {m_pressed.begin(), m_pressed.end()}; }
        [[nodiscard]] std::vector<uint64_t> releasedHashes() const override { return {m_released.begin(), m_released.end()}; }

        [[nodiscard]] bool hasButton(uint64_t button) const override;

        [[nodiscard]] bool hasAxis(uint64_t button) const override;

        void handleEvent(const SDL_Event &event) override;

        bool alive() override;

        void endFrame() override;

        [[nodiscard]] std::string buttonNameStr(uint64_t hash) const override;
        [[nodiscard]] int buttonIndex(uint64_t hash) const override;

        static uint64_t scancodeHash(SDL_Scancode sc);
    };
}

#endif
