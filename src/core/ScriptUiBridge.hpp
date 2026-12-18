#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace core {
    // Neutral seam between script bindings that expose a document-oriented UI and the concrete
    // UI backend (currently RmlUi). The backend installs an implementation at startup; without
    // one the script bindings simply do not expose UI APIs.
    class ScriptUiBridge {
    public:
        virtual ~ScriptUiBridge() = default;

        virtual uint64_t loadDocument(const std::string& path) = 0;
        virtual uint64_t loadDocumentFromMemory(const std::string& rml) = 0;
        virtual void closeDocument(uint64_t documentId) = 0;
        virtual bool setElementText(uint64_t documentId, const std::string& elementId,
                                    const std::string& text) = 0;
        virtual bool setElementVisible(uint64_t documentId, const std::string& elementId,
                                       bool visible) = 0;
        virtual uint64_t addClickCallback(uint64_t documentId, const std::string& elementId,
                                          std::function<void()> callback) = 0;
        // Removes a single click callback previously returned by addClickCallback().
        virtual void removeCallback(uint64_t handle) = 0;
        virtual void clearScriptCallbacks() = 0;
    };

    [[nodiscard]] ScriptUiBridge* scriptUiBridge();
    void setScriptUiBridge(ScriptUiBridge* bridge);
}
