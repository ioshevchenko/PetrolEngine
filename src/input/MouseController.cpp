#include "MouseController.hpp"
#include "core/Math/Hash64.hpp"

#include <string>
#include <utility>

namespace input {
    MouseController::MouseController(const std::string &type, bool connected, InputLayoutPtr layout)
        : Controller(type, connected)
        , m_layout(layout ? std::move(layout) : activeInputLayout()) {
        const auto& ml = m_layout->mouse;
        for (const int logical : ml.logicalButtonIndices()) {
            const std::string name = std::to_string(logical);
            const uint64_t hash = ml.buttonHashForLogical(logical);
            m_valid_buttons.insert(hash);
            m_hash_to_name[hash] = name;
        }

        const uint64_t wheelUp = ml.wheelUpHash();
        const uint64_t wheelDown = ml.wheelDownHash();
        m_valid_buttons.insert(wheelUp);
        m_valid_buttons.insert(wheelDown);
        m_hash_to_name[wheelUp] = ml.wheelUpName;
        m_hash_to_name[wheelDown] = ml.wheelDownName;

        m_valid_axes.insert(core::math::Hash64::hashString(ml.axisName, 0));
    }

    std::string MouseController::buttonName(int i) const {
        return m_layout->mouse.buttonName(i);
    }

    std::string MouseController::axisName(int) const {
        return m_layout->mouse.axisName;
    }

    std::string MouseController::callbackName(int i) const {
        return m_layout->mouse.callbackName(i);
    }

    int MouseController::numButtons() const {
        return m_layout->mouse.buttonCount;
    }

    int MouseController::numAxes() const {
        return m_layout->mouse.axisCount;
    }

    int MouseController::deviceId() const {
        return 1;
    }

    bool MouseController::down(const uint64_t button) const {
        return m_down.contains(button);
    }

    bool MouseController::pressed(const uint64_t button) const {
        return m_pressed.contains(button);
    }

    bool MouseController::released(const uint64_t button) const {
        return m_released.contains(button);
    }

    float MouseController::button(const uint64_t button) const {
        return down(button) ? 1.0f : 0.0f;
    }

    bool MouseController::anyPressed() const {
        return !m_pressed.empty();
    }

    bool MouseController::anyReleased() const {
        return !m_released.empty();
    }

    bool MouseController::anyDown() const {
        return !m_down.empty();
    }

    bool MouseController::hasButton(uint64_t button) const {
        return m_valid_buttons.contains(button);
    }

    bool MouseController::hasAxis(uint64_t axis) const {
        return m_valid_axes.contains(axis);
    }

    float MouseController::mouseX() const {
        return m_x;
    }

    float MouseController::mouseY() const {
        return m_y;
    }

    bool MouseController::alive() {
        return true;
    }

    void MouseController::handleEvent(const SDL_Event &event) {
        const auto& ml = m_layout->mouse;
        switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION:
                m_x = event.motion.x;
                m_y = event.motion.y;
                m_dx += event.motion.xrel;
                m_dy += event.motion.yrel;
                if (m_cb_mouse_move) m_cb_mouse_move(m_x, m_y);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                const uint64_t id = ml.buttonHashForSdl(event.button.button);
                const int logical = ml.logicalButton(event.button.button);
                if (id == 0 || logical < 0) break;
                m_down.insert(id);
                m_pressed.insert(id);
                m_last_pressed_button = logical;
                if (m_cb_mouse_press) m_cb_mouse_press(logical, m_x, m_y);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                const uint64_t id = ml.buttonHashForSdl(event.button.button);
                const int logical = ml.logicalButton(event.button.button);
                if (id == 0 || logical < 0) break;
                m_down.erase(id);
                m_released.insert(id);
                if (m_cb_mouse_release) m_cb_mouse_release(logical, m_x, m_y);
                if (logical == m_last_pressed_button) {
                    if (m_cb_mouse_click) m_cb_mouse_click(logical, m_x, m_y);
                    if (logical == m_last_click_button && (m_time - m_last_click_time) < DOUBLE_CLICK_THRESHOLD) {
                        if (m_cb_mouse_double_click) m_cb_mouse_double_click(logical, m_x, m_y);
                        m_last_click_button = -1;
                    } else {
                        m_last_click_button = logical;
                        m_last_click_time = m_time;
                    }
                }
                m_last_pressed_button = -1;
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                uint64_t hash = 0;
                int logical = -1;
                if (event.wheel.y > 0) {
                    hash = ml.wheelUpHash();
                    logical = ml.wheelUpIndex;
                } else if (event.wheel.y < 0) {
                    hash = ml.wheelDownHash();
                    logical = ml.wheelDownIndex;
                }
                if (hash == 0) break;
                m_pressed.insert(hash);
                m_released.insert(hash);
                if (m_cb_mouse_press) m_cb_mouse_press(logical, m_x, m_y);
                if (m_cb_mouse_release) m_cb_mouse_release(logical, m_x, m_y);
                // A wheel notch is not a click, so no mouse_click callback is emitted here.
                break;
            }
            default: ;
        }
    }

    void MouseController::endFrame() {
        m_pressed.clear();
        m_released.clear();
        m_dx = 0;
        m_dy = 0;
    }

    core::math::Vector3 MouseController::axis(uint64_t hash) const {
        return {m_dx, m_dy, 0};
    }

    core::math::Vector3 MouseController::mousePos() const {
        return {m_x, m_y, 0};
    }

    void MouseController::setMouseMoveCallback(std::function<void(float, float)> cb) {
        m_cb_mouse_move = std::move(cb);
    }

    void MouseController::setMousePressCallback(std::function<void(int, float, float)> cb) {
        m_cb_mouse_press = std::move(cb);
    }

    void MouseController::setMouseReleaseCallback(std::function<void(int, float, float)> cb) {
        m_cb_mouse_release = std::move(cb);
    }

    void MouseController::setMouseClickCallback(std::function<void(int, float, float)> cb) {
        m_cb_mouse_click = std::move(cb);
    }

    void MouseController::setMouseDoubleClickCallback(std::function<void(int, float, float)> cb) {
        m_cb_mouse_double_click = std::move(cb);
    }

    std::string MouseController::buttonNameStr(uint64_t hash) const {
        auto it = m_hash_to_name.find(hash);
        return it != m_hash_to_name.end() ? it->second : "";
    }

    int MouseController::buttonIndex(uint64_t hash) const {
        return m_layout->mouse.indexFromHash(hash);
    }

    uint64_t MouseController::buttonHash(uint8_t sdl_button) {
        return activeInputLayout()->mouse.buttonHashForSdl(sdl_button);
    }

    int MouseController::buttonIndexFromHash(uint64_t hash) {
        return activeInputLayout()->mouse.indexFromHash(hash);
    }
}
