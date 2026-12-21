#pragma once

#include <SDL3/SDL_events.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace core::package {
    class IPackageSource;
}

namespace render {
    class DiligentRenderer;
}

namespace rmlui {

    // How the host forwards SDL input to RmlUi and whether it blocks the game from receiving it.
    enum class UiInputMode {
        // Never consume input; the UI still renders and updates. HUD overlays use this mode.
        Passthrough,
        // Forward input to RmlUi, consuming it only while the cursor is over an interactive element
        // or a text input has focus.
        Interactive,
        // Forward input to RmlUi and consume all mouse/keyboard events, blocking game input.
        Modal,
    };

    // Owns the RmlUi global state and a single main context. RmlUi's interfaces are process
    // globals, so only one host may be initialized at a time.
    class RmlUiHost final {
    public:
        RmlUiHost();
        ~RmlUiHost();

        RmlUiHost(const RmlUiHost&) = delete;
        RmlUiHost& operator=(const RmlUiHost&) = delete;

        // Initializes RmlUi and its interfaces. renderer must outlive the host until
        // shutdown() is called; packageSource is optional and enables mount:// lookups.
        bool init(render::DiligentRenderer* renderer, int width, int height,
                  core::package::IPackageSource* packageSource = nullptr);
        // Initializes the host with a built-in no-op render interface for headless tools/tests.
        bool initHeadless(int width, int height,
                          core::package::IPackageSource* packageSource = nullptr);
        void shutdown();

        // The active host, if one has been initialized. RmlUi is a process-wide singleton,
        // so script bindings resolve the host through this instead of owning one.
        [[nodiscard]] static RmlUiHost* active();

        void resize(int width, int height);

        // Handle-oriented script API. RmlUi types never cross this boundary.
        uint64_t loadDocument(const std::string& path);
        uint64_t loadDocumentFromMemory(const std::string& rml);
        void closeDocument(uint64_t docId);
        bool setElementText(uint64_t docId, const std::string& elementId, const std::string& text);
        bool setElementInnerRml(uint64_t docId, const std::string& elementId, const std::string& rml);
        bool setElementVisible(uint64_t docId, const std::string& elementId, bool visible);
        bool setElementClass(uint64_t docId, const std::string& elementId,
                             const std::string& className, bool active);
        std::string getElementValue(uint64_t docId, const std::string& elementId) const;
        bool setElementValue(uint64_t docId, const std::string& elementId, const std::string& value);
        uint64_t onClick(uint64_t docId, const std::string& elementId, std::function<void()> callback);
        // Removes one script-visible click callback by the handle returned from onClick().
        bool offClick(uint64_t clickId);
        // Drops every script-visible click callback while keeping the documents open.
        // Call before a script VM is torn down or replaced.
        void clearScriptCallbacks();
        [[nodiscard]] std::size_t scriptCallbackCount() const;

        bool loadFontFace(const std::string& path, const std::string& family = "",
                          bool fallback = false);

        bool update();
        void render();

        // Default input mode is Passthrough.
        void setInputMode(UiInputMode mode);
        [[nodiscard]] UiInputMode inputMode() const;

        // Legacy passive overlay gate: when disabled, SDL input is ignored regardless of mode
        // while the document still updates and renders.
        void setInputEnabled(bool enabled);
        [[nodiscard]] bool inputEnabled() const;

        // Shows or hides RmlUi's built-in debugger (initialised lazily on first show).
        void setDebuggerVisible(bool visible);
        [[nodiscard]] bool debuggerVisible() const;

        // Feeds an SDL event into RmlUi. Returns true when the UI consumed the event, so
        // callers can keep it from reaching the game.
        bool handleSdlEvent(const SDL_Event& event);

        [[nodiscard]] bool initialized() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

}
