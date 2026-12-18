#include "InputLayout.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include "SDL3/SDL_gamepad.h"
#include "SDL3/SDL_keyboard.h"
#include "core/Math/Hash64.hpp"

namespace input {
    namespace {
        InputLayoutPtr& activeLayoutSlot() {
            static InputLayoutPtr layout =
                std::make_shared<InputLayout>(makeDefaultInputLayout());
            return layout;
        }
    }

    std::string KeyboardInputLayout::canonicalName(const SDL_Scancode scancode) const {
        const char* sdlName = SDL_GetScancodeName(scancode);
        if (!sdlName || *sdlName == '\0') return {};
        std::string name(sdlName);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (auto it = scancodeNameAliases.find(name); it != scancodeNameAliases.end())
            return it->second;
        return name;
    }

    uint64_t KeyboardInputLayout::buttonHash(const SDL_Scancode scancode) const {
        const std::string name = canonicalName(scancode);
        return name.empty() ? 0 : core::math::Hash64::hashString(name, 0);
    }

    int MouseInputLayout::logicalButton(const uint8_t sdlButton) const {
        if (sdlButton == 0 || static_cast<size_t>(sdlButton) >= sdlButtonToLogical.size()) return -1;
        return sdlButtonToLogical[sdlButton] >= 0 ? sdlButtonToLogical[sdlButton] : -1;
    }

    std::string MouseInputLayout::buttonName(const int logicalIndex) const {
        return buttonNamePrefix + std::to_string(logicalIndex);
    }

    std::string MouseInputLayout::callbackName(const int logicalIndex) const {
        if (logicalIndex == wheelUpIndex) return wheelUpName;
        if (logicalIndex == wheelDownIndex) return wheelDownName;
        return std::to_string(logicalIndex);
    }

    uint64_t MouseInputLayout::buttonHashForLogical(const int logicalIndex) const {
        if (logicalIndex < 0) return 0;
        return core::math::Hash64::hashString(buttonName(logicalIndex), 0);
    }

    uint64_t MouseInputLayout::buttonHashForSdl(const uint8_t sdlButton) const {
        const int logical = logicalButton(sdlButton);
        return logical < 0 ? 0 : buttonHashForLogical(logical);
    }

    uint64_t MouseInputLayout::wheelUpHash() const {
        return core::math::Hash64::hashString(wheelUpName, 0);
    }

    uint64_t MouseInputLayout::wheelDownHash() const {
        return core::math::Hash64::hashString(wheelDownName, 0);
    }

    std::vector<int> MouseInputLayout::logicalButtonIndices() const {
        std::vector<int> indices;
        for (size_t i = 1; i < sdlButtonToLogical.size(); ++i) {
            const int logical = sdlButtonToLogical[i];
            if (logical >= 0 && std::find(indices.begin(), indices.end(), logical) == indices.end())
                indices.push_back(logical);
        }
        return indices;
    }

    int MouseInputLayout::indexFromHash(const uint64_t hash) const {
        for (const int logical : logicalButtonIndices()) {
            if (hash == buttonHashForLogical(logical)) return logical;
        }
        if (hash == wheelUpHash()) return wheelUpIndex;
        if (hash == wheelDownHash()) return wheelDownIndex;
        return -1;
    }

    InputLayout makeDefaultInputLayout() {
        InputLayout layout;

        layout.keyboard.type = "keyboard";

        layout.mouse.type = "mouse";
        layout.mouse.sdlButtonToLogical = {-1, 0, 1, 2, 3, 4};
        layout.mouse.wheelUpIndex = 5;
        layout.mouse.wheelDownIndex = 6;
        layout.mouse.wheelUpName = "wheel_up";
        layout.mouse.wheelDownName = "wheel_down";
        layout.mouse.buttonNamePrefix = "mouse ";
        layout.mouse.axisName = "mouse";
        layout.mouse.buttonCount = 7;
        layout.mouse.axisCount = 3;

        layout.gamepad.type = "gamepad";
        layout.gamepad.buttons = {
            {SDL_GAMEPAD_BUTTON_SOUTH, "south", {}, {}},
            {SDL_GAMEPAD_BUTTON_EAST, "east", {}, {}},
            {SDL_GAMEPAD_BUTTON_WEST, "west", {}, {}},
            {SDL_GAMEPAD_BUTTON_NORTH, "north", {}, {}},
            {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "shoulder_left", {}, {}},
            {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "shoulder_right", {}, {}},
            {SDL_GAMEPAD_BUTTON_START, "start", {}, {}},
            {SDL_GAMEPAD_BUTTON_BACK, "back", {}, {}},
            {SDL_GAMEPAD_BUTTON_LEFT_STICK, "stick_left", {}, {}},
            {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "stick_right", {}, {}},
            {SDL_GAMEPAD_BUTTON_DPAD_UP, "dpad_up", {}, {}},
            {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "dpad_down", {}, {}},
            {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "dpad_left", {}, {}},
            {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "dpad_right", {}, {}},
        };
        layout.gamepad.leftTrigger = {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, "trigger_left", {}};
        layout.gamepad.rightTrigger = {SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, "trigger_right", {}};
        layout.gamepad.leftStickAxis = "left_stick";
        layout.gamepad.rightStickAxis = "right_stick";
        layout.gamepad.povAxis = "dpad";
        layout.gamepad.buttonCount = 16;
        layout.gamepad.axisCount = 2;

        return layout;
    }

    InputLayoutPtr activeInputLayout() {
        return activeLayoutSlot();
    }

    void setActiveInputLayout(InputLayoutPtr layout) {
        activeLayoutSlot() = layout ? std::move(layout)
                                    : std::make_shared<InputLayout>(makeDefaultInputLayout());
    }

    void resetActiveInputLayout() {
        setActiveInputLayout(nullptr);
    }
}
