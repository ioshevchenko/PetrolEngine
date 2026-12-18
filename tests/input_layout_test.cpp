#include "test_main.hpp"

#include "core/Math/Hash64.hpp"
#include "input/GamepadController.hpp"
#include "input/InputLayout.hpp"
#include "input/KeyboardController.hpp"
#include "input/MouseController.hpp"

#include "SDL3/SDL_keyboard.h"
#include "SDL3/SDL_mouse.h"


#include <memory>
#include <string>

namespace {
    uint64_t nameHash(const std::string& name) {
        return core::math::Hash64::hashString(name, 0);
    }
}

TEST_CASE(input_default_layout_uses_neutral_sdl_names_and_button_order) {
    input::resetActiveInputLayout();

    CHECK_EQ(input::activeInputLayout()->keyboard.canonicalName(SDL_SCANCODE_RETURN), std::string("return"));
    CHECK_EQ(input::activeInputLayout()->keyboard.canonicalName(SDL_SCANCODE_ESCAPE), std::string("escape"));
    CHECK_EQ(input::activeInputLayout()->keyboard.canonicalName(SDL_SCANCODE_PAGEUP), std::string("pageup"));
    CHECK_EQ(input::activeInputLayout()->keyboard.canonicalName(SDL_SCANCODE_PAGEDOWN), std::string("pagedown"));
    CHECK_EQ(input::KeyboardController::scancodeHash(SDL_SCANCODE_RETURN), nameHash("return"));

    CHECK_EQ(input::MouseController::buttonHash(SDL_BUTTON_LEFT), nameHash("mouse 0"));
    CHECK_EQ(input::MouseController::buttonHash(SDL_BUTTON_MIDDLE), nameHash("mouse 1"));
    CHECK_EQ(input::MouseController::buttonHash(SDL_BUTTON_RIGHT), nameHash("mouse 2"));
    CHECK_EQ(input::MouseController::buttonHash(SDL_BUTTON_X1), nameHash("mouse 3"));
    CHECK_EQ(input::MouseController::buttonHash(SDL_BUTTON_X2), nameHash("mouse 4"));
    CHECK_EQ(input::MouseController::buttonIndexFromHash(nameHash("mouse 0")), 0);
    CHECK_EQ(input::MouseController::buttonIndexFromHash(nameHash("mouse 2")), 2);
    CHECK_EQ(input::MouseController::buttonIndexFromHash(input::activeInputLayout()->mouse.wheelUpHash()),
             input::activeInputLayout()->mouse.wheelUpIndex);

    input::KeyboardController keyboard("keyboard", true);
    CHECK(keyboard.hasButton(nameHash("return")));
    CHECK(!keyboard.hasButton(nameHash("enter")));
    CHECK_EQ(keyboard.buttonNameStr(nameHash("return")), std::string("return"));

    input::MouseController mouse("mouse", true);
    CHECK(mouse.hasButton(nameHash("mouse 0")));
    CHECK(mouse.hasButton(input::activeInputLayout()->mouse.wheelUpHash()));
    CHECK_EQ(mouse.numButtons(), 7);
    CHECK_EQ(mouse.numAxes(), 3);
    CHECK_EQ(mouse.buttonName(0), std::string("mouse 0"));
    CHECK_EQ(mouse.axisName(0), std::string("mouse"));
    CHECK_EQ(mouse.callbackName(input::activeInputLayout()->mouse.wheelUpIndex),
             input::activeInputLayout()->mouse.wheelUpName);

    input::GamepadController pad(0);
    CHECK_EQ(pad.type(), std::string("gamepad"));
    CHECK(pad.hasButton(nameHash("south")));
    CHECK(pad.hasButton(nameHash("dpad_up")));
    CHECK(!pad.hasButton(nameHash("a")));
    CHECK(pad.hasAxis(nameHash("left_stick")));
    CHECK(pad.hasAxis(nameHash("right_stick")));
    CHECK(pad.hasAxis(nameHash("dpad")));
    CHECK(!pad.hasAxis(nameHash("direction")));
}

TEST_CASE(input_layout_can_be_injected_per_controller_without_overriding_global) {
    input::resetActiveInputLayout();

    auto custom = std::make_shared<input::InputLayout>(input::makeDefaultInputLayout());
    custom->keyboard.scancodeNameAliases["f7"] = "probe_f7";

    input::KeyboardController keyboard("keyboard", true, custom);
    CHECK(keyboard.hasButton(nameHash("probe_f7")));
    CHECK(!keyboard.hasButton(nameHash("f7")));
    CHECK_EQ(input::KeyboardController::scancodeHash(SDL_SCANCODE_F7), nameHash("f7"));
}

