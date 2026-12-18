#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/Math/Vector3.hpp"
#include "SDL3/SDL_events.h"

namespace input {

    class Controller {
        std::string mType;
        bool mConnected;

    protected:
        // Live connect state for permanent controller slots (gamepads) whose physical device
        // comes and goes while the slot object persists.
        void setConnected(bool connected) { mConnected = connected; }

    public:
        virtual ~Controller() = default;

        Controller(std::string  type, bool connected)
            : mType(std::move(type)), mConnected(connected) {}

        [[nodiscard]] std::string type() const { return mType; }
        [[nodiscard]] bool connected() const { return mConnected; }
        [[nodiscard]] virtual int numButtons() const = 0;
        [[nodiscard]] virtual int numAxes() const = 0;
        // Name of button/axis INDEX i, as this device names it. Must be virtual so the name
        // round-trips back to a real button of this device when a virtual controller connects
        // through button_name(i).
        [[nodiscard]] virtual std::string buttonName(int i) const { return "button_" + std::to_string(i); }
        [[nodiscard]] virtual std::string axisName(int i) const { return "axis_" + std::to_string(i); }
        [[nodiscard]] virtual int deviceId() const = 0;

        [[nodiscard]] virtual bool down(uint64_t button) const = 0;
        [[nodiscard]] virtual bool pressed(uint64_t button) const = 0;
        [[nodiscard]] virtual bool released(uint64_t button) const = 0;
        [[nodiscard]] virtual float button(uint64_t button) const = 0;
        [[nodiscard]] virtual bool anyPressed() const = 0;
        [[nodiscard]] virtual bool anyReleased() const = 0;
        [[nodiscard]] virtual bool anyDown() const = 0;
        // Button-name hashes currently down/pressed/released. Default empty; real controllers
        // expose their edge sets.
        [[nodiscard]] virtual std::vector<uint64_t> downHashes() const { return {}; }
        [[nodiscard]] virtual std::vector<uint64_t> pressedHashes() const { return {}; }
        [[nodiscard]] virtual std::vector<uint64_t> releasedHashes() const { return {}; }
        [[nodiscard]] virtual bool hasButton(uint64_t button) const = 0;
        [[nodiscard]] virtual bool hasAxis(uint64_t button) const = 0;
        [[nodiscard]] virtual core::math::Vector3 axis(uint64_t hash) const { return {0,0,0}; }
        [[nodiscard]] virtual core::math::Vector3 mousePos() const { return {0,0,0}; }
        [[nodiscard]] virtual std::string buttonNameStr(uint64_t hash) const { return ""; }
        [[nodiscard]] virtual int buttonIndex(uint64_t hash) const { return -1; }
        virtual bool alive() = 0;
        virtual void handleEvent(const SDL_Event &event) = 0;
        virtual void endFrame() = 0;
    };
}
