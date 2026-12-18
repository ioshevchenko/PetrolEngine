#pragma once
#include <memory>
#include <vector>
#include <string>
#include "Controller.hpp"
#include "InputLayout.hpp"
#include "MouseController.hpp"
#include "GamepadController.hpp"
#include "VirtualController.hpp"
#include "core/Singleton.hpp"

namespace input {
    class InputSystem : public core::Singleton<InputSystem> {
    public:
        // Permanent gamepad slots, mirroring the fixed XInput slots exposed by the original
        // engine (it always creates 4 controller objects at startup regardless of what's plugged
        // in). Keeping the slots permanent means the script controller wrapper exists from the
        // start and its per-frame connected() polling picks up hot-plug on its own.
        static constexpr int kGamepadSlots = 4;

    private:
        InputLayoutPtr m_layout;
        std::shared_ptr<Controller> mKeyboard;
        std::shared_ptr<MouseController> mMouse;
        std::vector<std::shared_ptr<GamepadController> > mGamepadSlots; // always kGamepadSlots entries
        std::vector<std::shared_ptr<VirtualController> > mVirtualControllers;

        // Bind a newly connected pad to a free slot; unbind on removal. Slot objects persist.
        void bindGamepad(SDL_JoystickID id);
        void unbindGamepad(SDL_JoystickID id);

    public:
        // Uses the supplied layout, or the process-wide active layout when omitted.
        explicit InputSystem(InputLayoutPtr layout = nullptr);

        [[nodiscard]] Controller *keyboard() const { return mKeyboard.get(); }
        [[nodiscard]] MouseController *mouse() const { return mMouse.get(); }

        // index 0 = keyboard, 1 = mouse, 2..(2+kGamepadSlots-1) = permanent gamepad slots
        // (present even when empty).
        int numControllers() const { return 2 + kGamepadSlots; }
        // Highest real-controller index (mouse at 1, then the permanent gamepad slots).
        int numRealControllers() const { return 1 + kGamepadSlots; }

        [[nodiscard]] Controller *controller(int index) const;

        VirtualController *createVirtualController(const std::string &name);

        void handleEvent(const SDL_Event &event);

        void endFrame() const;

        // System clipboard access (backed by SDL). Static because the clipboard is a
        // global OS resource, not per-InputSystem state.
        static std::string getClipboard();
        static void setClipboard(const std::string &text);

        void destroyVirtualController(VirtualController *) {
        }

        // Whether the OS mouse should be captured (SDL relative mode). Set true while an fps look
        // axis callback is active and false in menus, so the cursor doesn't escape the window
        // during play but stays free for menu clicks. main.cpp applies it to SDL.
        void setWantMouseCapture(bool b) { m_wantMouseCapture = b; }
        [[nodiscard]] bool wantMouseCapture() const { return m_wantMouseCapture; }

    private:
        bool m_wantMouseCapture = false;
    };
}
