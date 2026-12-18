#include "InputSystem.hpp"

#include <cstdio>
#include <utility>

#include "SDL3/SDL_gamepad.h"
#include "SDL3/SDL_init.h"
#include "SDL3/SDL_clipboard.h"
#include "KeyboardController.hpp"
#include "MouseController.hpp"

namespace input {
    std::string InputSystem::getClipboard() {
        char *text = SDL_GetClipboardText(); // never null; "" when empty/unsupported
        std::string result = text ? text : "";
        SDL_free(text);
        return result;
    }

    void InputSystem::setClipboard(const std::string &text) {
        SDL_SetClipboardText(text.c_str());
    }

    void InputSystem::bindGamepad(SDL_JoystickID id) {
        // Already bound? (a stray duplicate ADDED)
        for (auto& s : mGamepadSlots) if (!s->isEmpty() && s->joystickId() == id) return;

        // Find the first free permanent slot (mirrors XInput user slots filling 0..3).
        std::shared_ptr<GamepadController> free;
        for (auto& s : mGamepadSlots) if (s->isEmpty()) { free = s; break; }
        if (!free) {
            std::printf("[input] gamepad id=%u ignored: all %d slots in use\n", (unsigned)id, kGamepadSlots);
            return;
        }

        SDL_Gamepad* pad = SDL_OpenGamepad(id);
        if (!pad) {
            std::printf("[input] SDL_OpenGamepad(%u) failed: %s\n", (unsigned)id, SDL_GetError());
            return;
        }
        free->bind(pad, id);
        std::printf("[input] gamepad bound: id=%u slot=%d name='%s'\n",
                    (unsigned)id, free->slot(), SDL_GetGamepadName(pad) ? SDL_GetGamepadName(pad) : "?");
    }

    void InputSystem::unbindGamepad(SDL_JoystickID id) {
        for (auto& s : mGamepadSlots) {
            if (!s->isEmpty() && s->joystickId() == id) {
                std::printf("[input] gamepad unbound: id=%u slot=%d\n", (unsigned)id, s->slot());
                s->unbind();
                return;
            }
        }
    }

    InputSystem::InputSystem(InputLayoutPtr layout)
        : m_layout(layout ? std::move(layout) : activeInputLayout())
        , mKeyboard(std::make_shared<KeyboardController>(m_layout->keyboard.type, true, m_layout))
        , mMouse(std::make_shared<MouseController>(m_layout->mouse.type, true, m_layout)) {
        // Create the permanent (initially empty) gamepad slots up front.
        mGamepadSlots.reserve(kGamepadSlots);
        for (int i = 0; i < kGamepadSlots; ++i)
            mGamepadSlots.push_back(std::make_shared<GamepadController>(i, m_layout));

        // Bind whatever pads are already connected (GAMEPAD_ADDED isn't always delivered for
        // devices present before init).
        int count = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
            std::printf("[input] startup gamepads: %d (slots=%d)\n", count, kGamepadSlots);
            for (int i = 0; i < count; ++i) bindGamepad(ids[i]);
            SDL_free(ids);
        }
    }

    Controller* InputSystem::controller(int index) const {
        if (index == 0) return mKeyboard.get();
        if (index == 1) return mMouse.get();
        int g = index - 2;
        if (g >= 0 && g < static_cast<int>(mGamepadSlots.size())) return mGamepadSlots[g].get();
        return nullptr;
    }

    VirtualController* InputSystem::createVirtualController(const std::string& name) {
        auto vc = std::make_shared<VirtualController>(name);
        mVirtualControllers.push_back(vc);
        return vc.get();
    }

    void InputSystem::handleEvent(const SDL_Event &event) {
        // Bind/unbind pads to permanent slots as they connect; the slot objects themselves stay.
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            bindGamepad(event.gdevice.which);
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            unbindGamepad(event.gdevice.which);
            return;
        }

        mKeyboard->handleEvent(event);
        mMouse->handleEvent(event);
        for (auto& s : mGamepadSlots) s->handleEvent(event); // empty slots ignore input
    }

    void InputSystem::endFrame() const {
        mKeyboard->endFrame();
        mMouse->endFrame();
        for (auto& s : mGamepadSlots) s->endFrame();
    }
}
