#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "SDL3/SDL_scancode.h"

namespace input {
    // Neutral description of how physical SDL inputs are named and indexed for a game/API
    // layer. The core controllers only know SDL event/scancode/button/axis ids; any game-specific
    // naming table or logical index remapping is supplied through this struct. The default layout
    // keeps SDL's own names and natural button ordering; a module can install an override before
    // InputSystem/controllers are created.
    struct KeyboardInputLayout {
        std::string type = "keyboard";
        // Lowercased SDL scancode name -> canonical button name.
        std::unordered_map<std::string, std::string> scancodeNameAliases;

        [[nodiscard]] std::string canonicalName(SDL_Scancode scancode) const;
        [[nodiscard]] uint64_t buttonHash(SDL_Scancode scancode) const;
    };

    struct MouseInputLayout {
        std::string type = "mouse";
        // SDL_BUTTON_* -> logical button index, indexed by SDL button id (1..5); -1 = unmapped.
        std::array<int, 6> sdlButtonToLogical = {-1, 0, 1, 2, 3, 4};
        int wheelUpIndex = 5;
        int wheelDownIndex = 6;
        std::string wheelUpName = "wheel_up";
        std::string wheelDownName = "wheel_down";
        std::string buttonNamePrefix = "mouse ";
        std::string axisName = "mouse";
        int buttonCount = 7;
        int axisCount = 3;

        [[nodiscard]] int logicalButton(uint8_t sdlButton) const;
        [[nodiscard]] std::string buttonName(int logicalIndex) const;
        [[nodiscard]] std::string callbackName(int logicalIndex) const;
        [[nodiscard]] uint64_t buttonHashForLogical(int logicalIndex) const;
        [[nodiscard]] uint64_t buttonHashForSdl(uint8_t sdlButton) const;
        [[nodiscard]] uint64_t wheelUpHash() const;
        [[nodiscard]] uint64_t wheelDownHash() const;
        [[nodiscard]] std::vector<int> logicalButtonIndices() const;
        [[nodiscard]] int indexFromHash(uint64_t hash) const;
    };

    struct GamepadButtonLayout {
        int sdlButton = -1;
        std::string name;
        std::string alternateName;
        std::string indexAlias;
    };

    struct GamepadTriggerLayout {
        int sdlAxis = -1;
        std::string name;
        std::string indexAlias;
    };

    struct GamepadInputLayout {
        std::string type = "gamepad";
        std::vector<GamepadButtonLayout> buttons;
        GamepadTriggerLayout leftTrigger;
        GamepadTriggerLayout rightTrigger;
        std::string leftStickAxis = "left_stick";
        std::string rightStickAxis = "right_stick";
        std::string povAxis = "dpad";
        int buttonCount = 16;
        int axisCount = 2;
    };

    struct InputLayout {
        KeyboardInputLayout keyboard;
        MouseInputLayout mouse;
        GamepadInputLayout gamepad;
    };

    using InputLayoutPtr = std::shared_ptr<const InputLayout>;

    [[nodiscard]] InputLayout makeDefaultInputLayout();
    [[nodiscard]] InputLayoutPtr activeInputLayout();
    void setActiveInputLayout(InputLayoutPtr layout);
    void resetActiveInputLayout();
}
