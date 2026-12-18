#include "KeyboardController.hpp"

#include <cstdio>
#include <utility>

#include "SDL3/SDL_keyboard.h"
#include "SDL3/SDL_timer.h"
#include "core/Math/Hash64.hpp"

namespace input {
    KeyboardController::KeyboardController(const std::string &type, bool connected, InputLayoutPtr layout)
        : Controller(type, connected)
        , m_layout(layout ? std::move(layout) : activeInputLayout()) {
        for (int i = 0; i < SDL_SCANCODE_COUNT; ++i) {
            std::string name = m_layout->keyboard.canonicalName(static_cast<SDL_Scancode>(i));
            if (name.empty()) continue;

            auto hash = core::math::Hash64::hashString(name, 0);
            m_scancode_to_hash[i] = hash;
            m_hash_to_name[hash] = name;
            m_valid_buttons.insert(hash);
        }

        SDL_GetKeyboardState(&m_key_count);
    }

    int KeyboardController::numButtons() const {
        return m_key_count;
    }

    int KeyboardController::numAxes() const {
        return 0;
    }

    int KeyboardController::deviceId() const {
        return 0;
    }

    bool KeyboardController::down(uint64_t button) const {
        if (m_down.contains(button)) return true;
        // Hold latch: remote-desktop tools deliver a held key as a rapid stream of
        // discrete down+up events, so m_down rarely reflects a hold at query time. Treat a key as
        // still down for a short window after its last press so held-state input (movement/aim,
        // which polls down()/button()) works over such connections. Locally a real hold keeps the
        // key in m_down and this path is irrelevant.
        const auto it = m_last_down_ms.find(button);
        return it != m_last_down_ms.end() && (SDL_GetTicks() - it->second) < 120u;
    }

    bool KeyboardController::pressed(uint64_t button) const {
        return m_pressed.contains(button);
    }

    bool KeyboardController::released(uint64_t button) const {
        return m_released.contains(button);
    }

    float KeyboardController::button(uint64_t button) const {
        return down(button) ? 1.0f : 0.0f;
    }

    bool KeyboardController::anyPressed() const {
        return !m_pressed.empty();
    }

    bool KeyboardController::anyReleased() const {
        return !m_released.empty();
    }

    bool KeyboardController::anyDown() const {
        return !m_down.empty();
    }

    bool KeyboardController::hasButton(uint64_t button) const {
        return m_valid_buttons.contains(button);
    }

    bool KeyboardController::hasAxis(uint64_t button) const {
        return false;
    }

    void KeyboardController::handleEvent(const SDL_Event &event) {
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            if (event.key.repeat) return;

            uint64_t id = m_scancode_to_hash[event.key.scancode];
            if (id == 0) return;

            if (event.type == SDL_EVENT_KEY_DOWN) {
                m_down.insert(id);
                m_pressed.insert(id);
                m_last_down_ms[id] = SDL_GetTicks();
            } else {
                m_down.erase(id);
                m_released.insert(id);
            }
        }
    }

    bool KeyboardController::alive() {
        return true;
    }

    void KeyboardController::endFrame() {
        m_pressed.clear();
        m_released.clear();
    }

    std::string KeyboardController::buttonNameStr(uint64_t hash) const {
        auto it = m_hash_to_name.find(hash);
        return it != m_hash_to_name.end() ? it->second : "";
    }

    int KeyboardController::buttonIndex(uint64_t hash) const {
        for (int i = 0; i < SDL_SCANCODE_COUNT; ++i) {
            if (m_scancode_to_hash[i] == hash) return i;
        }
        return -1;
    }

    uint64_t KeyboardController::scancodeHash(SDL_Scancode sc) {
        return activeInputLayout()->keyboard.buttonHash(sc);
    }
}
