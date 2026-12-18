#pragma once
#include <string>
#include <variant>
#include <vector>
#include "Controller.hpp"

namespace input {
    class VirtualController {
        std::string mName;
        bool mEnabled = false;

        struct ButtonMapping {
            std::variant<Controller*, VirtualController*> m_controller;
            uint64_t m_button;
            uint64_t m_virtual_button;
        };

        std::vector<ButtonMapping> m_buttons;

    public:
        // Axis connections drive virtual axes ("look", "move") from physical inputs. A source is
        // either a physical axis (mouse) or a button (WASD); it feeds one component (or the whole
        // vector when component < 0) of the destination virtual axis, remapping [srcMin,srcMax] ->
        // [destMin,destMax]. Multiple mappings on the same destination sum (e.g. a/d, w/s).
        struct AxisMapping {
            std::variant<Controller*, VirtualController*> m_src;
            bool m_srcIsButton = false;
            uint64_t m_srcInput = 0;
            int m_srcComponent = -1;   // -1 = full vector (mouse look); else 0/1/2
            float m_srcMin = 0.f, m_srcMax = 1.f;
            uint64_t m_destAxis = 0;
            int m_destComponent = -1;  // -1 = full vector; else 0/1/2
            float m_destMin = 0.f, m_destMax = 1.f;
        };

    private:
        std::vector<AxisMapping> m_axes;
        std::vector<uint64_t> m_declaredAxes;

    public:
        explicit VirtualController(const std::string& name) : mName(name) {}

        const std::string& name() const { return mName; }

        void clearConnections() { m_buttons.clear(); m_axes.clear(); }

        void connectButton(Controller* src, uint64_t from, uint64_t to) {
            m_buttons.push_back({src, from, to});
        }
        void connectButton(VirtualController* src, uint64_t from, uint64_t to) {
            m_buttons.push_back({src, from, to});
        }
        void connectAxis(const AxisMapping& m) { m_axes.push_back(m); }
        void addDeclaredAxis(uint64_t hash) { m_declaredAxes.push_back(hash); }
        [[nodiscard]] core::math::Vector3 axis(uint64_t hash) const;
        [[nodiscard]] bool connected() const;
        [[nodiscard]] bool alive() const;
        std::string type() const { return "virtual"; }
        [[nodiscard]] int numButtons() const;
        [[nodiscard]] int numAxes() const;
        [[nodiscard]] bool hasAxis() const;
        [[nodiscard]] bool hasAxis(uint64_t hash) const;
        [[nodiscard]] bool hasButton(uint64_t hash) const;
        void setEnabled(bool e) { mEnabled = e; }
        [[nodiscard]] bool enabled() const { return mEnabled; }
        void clearTriggers() {}
        void clearAxisTriggers() {}

        int addTrigger();
        int addReleaseTrigger();
        int addAxisTrigger();

        void removeTrigger() {}
        [[nodiscard]] bool down(uint64_t hash) const;
        [[nodiscard]] bool pressed(uint64_t hash) const;
        [[nodiscard]] bool released(uint64_t hash) const;
        [[nodiscard]] bool touch() const;
        [[nodiscard]] bool touchPressed() const;
        [[nodiscard]] bool touchReleased() const;
        [[nodiscard]] float button(uint64_t hash) const;
        bool anyPressed() const;
        // Virtual-button hashes currently down/pressed/released (mapped from sources).
        [[nodiscard]] std::vector<uint64_t> downHashes() const;
        [[nodiscard]] std::vector<uint64_t> pressedHashes() const;
        [[nodiscard]] std::vector<uint64_t> releasedHashes() const;
    };
}
