#pragma once

#include "core/ScriptUiBridge.hpp"
#include "rmlui/RmlUiHost.hpp"

#include <utility>

namespace core {
    // Forwards the neutral script UI bridge to the active RmlUi host. Lives in the base
    // executable/tests (which link RmlUi when enabled) instead of coupling script bindings to it.
    class RmlUiScriptBridge final : public ScriptUiBridge {
    public:
        uint64_t loadDocument(const std::string& path) override {
            auto* host = rmlui::RmlUiHost::active();
            return host ? host->loadDocument(path) : 0;
        }

        uint64_t loadDocumentFromMemory(const std::string& rml) override {
            auto* host = rmlui::RmlUiHost::active();
            return host ? host->loadDocumentFromMemory(rml) : 0;
        }

        void closeDocument(uint64_t documentId) override {
            if (auto* host = rmlui::RmlUiHost::active()) host->closeDocument(documentId);
        }

        bool setElementText(uint64_t documentId, const std::string& elementId,
                            const std::string& text) override {
            auto* host = rmlui::RmlUiHost::active();
            return host && host->setElementText(documentId, elementId, text);
        }

        bool setElementVisible(uint64_t documentId, const std::string& elementId,
                               bool visible) override {
            auto* host = rmlui::RmlUiHost::active();
            return host && host->setElementVisible(documentId, elementId, visible);
        }

        uint64_t addClickCallback(uint64_t documentId, const std::string& elementId,
                                  std::function<void()> callback) override {
            auto* host = rmlui::RmlUiHost::active();
            if (!host) return 0;
            return host->onClick(documentId, elementId, std::move(callback));
        }

        void removeCallback(uint64_t handle) override {
            if (auto* host = rmlui::RmlUiHost::active()) host->offClick(handle);
        }

        void clearScriptCallbacks() override {
            if (auto* host = rmlui::RmlUiHost::active()) host->clearScriptCallbacks();
        }
    };
}
