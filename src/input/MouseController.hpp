#ifndef PETROLENGINE_MOUSECONTROLLER_HPP
#define PETROLENGINE_MOUSECONTROLLER_HPP
#include <functional>
#include <unordered_map>
#include <unordered_set>

#include "Controller.hpp"
#include "InputLayout.hpp"

namespace input {
    class MouseController : public Controller {
        InputLayoutPtr m_layout;
        float m_x = 0.0f;
        float m_y = 0.0f;
        float m_dx = 0, m_dy = 0;

        std::pmr::unordered_set<uint64_t> m_down;
        std::pmr::unordered_set<uint64_t> m_pressed;
        std::pmr::unordered_set<uint64_t> m_released;
        std::pmr::unordered_set<uint64_t> m_valid_buttons;
        std::pmr::unordered_set<uint64_t> m_valid_axes;
        std::unordered_map<uint64_t, std::string> m_hash_to_name;

        std::function<void(float, float)> m_cb_mouse_move;             // (x, y)
        std::function<void(int, float, float)> m_cb_mouse_press;       // (button, x, y)
        std::function<void(int, float, float)> m_cb_mouse_release;     // (button, x, y)
        std::function<void(int, float, float)> m_cb_mouse_click;       // (button, x, y)
        std::function<void(int, float, float)> m_cb_mouse_double_click;// (button, x, y)

        int m_last_pressed_button = -1;
        int m_last_click_button = -1;
        float m_last_click_time = 0.f;
        float m_time = 0.f;
        static constexpr float DOUBLE_CLICK_THRESHOLD = 0.3f;

    public:
        MouseController(const std::string &type, bool connected, InputLayoutPtr layout = nullptr);

        // Mouse buttons are named by the layout's prefix + logical index ("mouse 0" by default);
        // wheel inputs use the layout's wheel names. Name strings round-trip back to the hashes
        // inserted by handleEvent so script-side button lookup stays one-to-one.
        [[nodiscard]] std::string buttonName(int i) const override;
        [[nodiscard]] std::string axisName(int i) const override;

        // Name passed to press/release/click callbacks for a logical mouse button index.
        [[nodiscard]] std::string callbackName(int i) const;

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

        [[nodiscard]] float mouseX() const;

        [[nodiscard]] float mouseY() const;

        bool alive() override;

        void handleEvent(const SDL_Event &event) override;

        void endFrame() override;

        [[nodiscard]] core::math::Vector3 axis(uint64_t hash) const override;
        [[nodiscard]] core::math::Vector3 mousePos() const override;

        void setMouseMoveCallback(std::function<void(float, float)>);
        void setMousePressCallback(std::function<void(int, float, float)>);
        void setMouseReleaseCallback(std::function<void(int, float, float)>);
        void setMouseClickCallback(std::function<void(int, float, float)>);
        void setMouseDoubleClickCallback(std::function<void(int, float, float)>);

        void tickTime(float dt) { m_time += dt; }

        [[nodiscard]] std::string buttonNameStr(uint64_t hash) const override;
        [[nodiscard]] int buttonIndex(uint64_t hash) const override;

        static uint64_t buttonHash(uint8_t sdl_button);
        static int buttonIndexFromHash(uint64_t hash);
    };
}

#endif
