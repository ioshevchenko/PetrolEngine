#include "RmlUiHost.hpp"

#include "RmlFileInterface.hpp"
#include "RmlRenderInterface.hpp"
#include "RmlSystemInterface.hpp"
#include "render/DiligentRenderer.hpp"
#include "core/Package/IPackageSource.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Core/Input.h>
#include <RmlUi/Core/RenderInterface.h>

#if __has_include(<RmlUi/Debugger/Debugger.h>)
#include <RmlUi/Debugger/Debugger.h>
#define PETROL_RMLUI_HAS_DEBUGGER 1
#else
#define PETROL_RMLUI_HAS_DEBUGGER 0
#endif

#include <SDL3/SDL_keycode.h>

#include <atomic>
#include <cstdio>
#include <unordered_map>
#include <utility>

namespace rmlui {

    namespace {

        Rml::Input::KeyIdentifier convertKey(SDL_Keycode key) {
            switch (key) {
                case SDLK_UNKNOWN:      return Rml::Input::KI_UNKNOWN;
                case SDLK_ESCAPE:       return Rml::Input::KI_ESCAPE;
                case SDLK_SPACE:        return Rml::Input::KI_SPACE;
                case SDLK_0:            return Rml::Input::KI_0;
                case SDLK_1:            return Rml::Input::KI_1;
                case SDLK_2:            return Rml::Input::KI_2;
                case SDLK_3:            return Rml::Input::KI_3;
                case SDLK_4:            return Rml::Input::KI_4;
                case SDLK_5:            return Rml::Input::KI_5;
                case SDLK_6:            return Rml::Input::KI_6;
                case SDLK_7:            return Rml::Input::KI_7;
                case SDLK_8:            return Rml::Input::KI_8;
                case SDLK_9:            return Rml::Input::KI_9;
                case SDLK_A:            return Rml::Input::KI_A;
                case SDLK_B:            return Rml::Input::KI_B;
                case SDLK_C:            return Rml::Input::KI_C;
                case SDLK_D:            return Rml::Input::KI_D;
                case SDLK_E:            return Rml::Input::KI_E;
                case SDLK_F:            return Rml::Input::KI_F;
                case SDLK_G:            return Rml::Input::KI_G;
                case SDLK_H:            return Rml::Input::KI_H;
                case SDLK_I:            return Rml::Input::KI_I;
                case SDLK_J:            return Rml::Input::KI_J;
                case SDLK_K:            return Rml::Input::KI_K;
                case SDLK_L:            return Rml::Input::KI_L;
                case SDLK_M:            return Rml::Input::KI_M;
                case SDLK_N:            return Rml::Input::KI_N;
                case SDLK_O:            return Rml::Input::KI_O;
                case SDLK_P:            return Rml::Input::KI_P;
                case SDLK_Q:            return Rml::Input::KI_Q;
                case SDLK_R:            return Rml::Input::KI_R;
                case SDLK_S:            return Rml::Input::KI_S;
                case SDLK_T:            return Rml::Input::KI_T;
                case SDLK_U:            return Rml::Input::KI_U;
                case SDLK_V:            return Rml::Input::KI_V;
                case SDLK_W:            return Rml::Input::KI_W;
                case SDLK_X:            return Rml::Input::KI_X;
                case SDLK_Y:            return Rml::Input::KI_Y;
                case SDLK_Z:            return Rml::Input::KI_Z;
                case SDLK_SEMICOLON:    return Rml::Input::KI_OEM_1;
                case SDLK_PLUS:         return Rml::Input::KI_OEM_PLUS;
                case SDLK_COMMA:        return Rml::Input::KI_OEM_COMMA;
                case SDLK_MINUS:        return Rml::Input::KI_OEM_MINUS;
                case SDLK_PERIOD:       return Rml::Input::KI_OEM_PERIOD;
                case SDLK_SLASH:        return Rml::Input::KI_OEM_2;
                case SDLK_GRAVE:        return Rml::Input::KI_OEM_3;
                case SDLK_LEFTBRACKET:  return Rml::Input::KI_OEM_4;
                case SDLK_BACKSLASH:    return Rml::Input::KI_OEM_5;
                case SDLK_RIGHTBRACKET: return Rml::Input::KI_OEM_6;
                case SDLK_DBLAPOSTROPHE:return Rml::Input::KI_OEM_7;
                case SDLK_KP_0:         return Rml::Input::KI_NUMPAD0;
                case SDLK_KP_1:         return Rml::Input::KI_NUMPAD1;
                case SDLK_KP_2:         return Rml::Input::KI_NUMPAD2;
                case SDLK_KP_3:         return Rml::Input::KI_NUMPAD3;
                case SDLK_KP_4:         return Rml::Input::KI_NUMPAD4;
                case SDLK_KP_5:         return Rml::Input::KI_NUMPAD5;
                case SDLK_KP_6:         return Rml::Input::KI_NUMPAD6;
                case SDLK_KP_7:         return Rml::Input::KI_NUMPAD7;
                case SDLK_KP_8:         return Rml::Input::KI_NUMPAD8;
                case SDLK_KP_9:         return Rml::Input::KI_NUMPAD9;
                case SDLK_KP_ENTER:     return Rml::Input::KI_NUMPADENTER;
                case SDLK_KP_MULTIPLY:  return Rml::Input::KI_MULTIPLY;
                case SDLK_KP_PLUS:      return Rml::Input::KI_ADD;
                case SDLK_KP_MINUS:     return Rml::Input::KI_SUBTRACT;
                case SDLK_KP_PERIOD:    return Rml::Input::KI_DECIMAL;
                case SDLK_KP_DIVIDE:    return Rml::Input::KI_DIVIDE;
                case SDLK_KP_EQUALS:    return Rml::Input::KI_OEM_NEC_EQUAL;
                case SDLK_BACKSPACE:    return Rml::Input::KI_BACK;
                case SDLK_TAB:          return Rml::Input::KI_TAB;
                case SDLK_CLEAR:        return Rml::Input::KI_CLEAR;
                case SDLK_RETURN:       return Rml::Input::KI_RETURN;
                case SDLK_PAUSE:        return Rml::Input::KI_PAUSE;
                case SDLK_CAPSLOCK:     return Rml::Input::KI_CAPITAL;
                case SDLK_PAGEUP:       return Rml::Input::KI_PRIOR;
                case SDLK_PAGEDOWN:     return Rml::Input::KI_NEXT;
                case SDLK_END:          return Rml::Input::KI_END;
                case SDLK_HOME:         return Rml::Input::KI_HOME;
                case SDLK_LEFT:         return Rml::Input::KI_LEFT;
                case SDLK_UP:           return Rml::Input::KI_UP;
                case SDLK_RIGHT:        return Rml::Input::KI_RIGHT;
                case SDLK_DOWN:         return Rml::Input::KI_DOWN;
                case SDLK_INSERT:       return Rml::Input::KI_INSERT;
                case SDLK_DELETE:       return Rml::Input::KI_DELETE;
                case SDLK_HELP:         return Rml::Input::KI_HELP;
                case SDLK_F1:           return Rml::Input::KI_F1;
                case SDLK_F2:           return Rml::Input::KI_F2;
                case SDLK_F3:           return Rml::Input::KI_F3;
                case SDLK_F4:           return Rml::Input::KI_F4;
                case SDLK_F5:           return Rml::Input::KI_F5;
                case SDLK_F6:           return Rml::Input::KI_F6;
                case SDLK_F7:           return Rml::Input::KI_F7;
                case SDLK_F8:           return Rml::Input::KI_F8;
                case SDLK_F9:           return Rml::Input::KI_F9;
                case SDLK_F10:          return Rml::Input::KI_F10;
                case SDLK_F11:          return Rml::Input::KI_F11;
                case SDLK_F12:          return Rml::Input::KI_F12;
                case SDLK_F13:          return Rml::Input::KI_F13;
                case SDLK_F14:          return Rml::Input::KI_F14;
                case SDLK_F15:          return Rml::Input::KI_F15;
                case SDLK_NUMLOCKCLEAR: return Rml::Input::KI_NUMLOCK;
                case SDLK_SCROLLLOCK:   return Rml::Input::KI_SCROLL;
                case SDLK_LSHIFT:       return Rml::Input::KI_LSHIFT;
                case SDLK_RSHIFT:       return Rml::Input::KI_RSHIFT;
                case SDLK_LCTRL:        return Rml::Input::KI_LCONTROL;
                case SDLK_RCTRL:        return Rml::Input::KI_RCONTROL;
                case SDLK_LALT:         return Rml::Input::KI_LMENU;
                case SDLK_RALT:         return Rml::Input::KI_RMENU;
                case SDLK_LGUI:         return Rml::Input::KI_LMETA;
                case SDLK_RGUI:         return Rml::Input::KI_RMETA;
                default:                return Rml::Input::KI_UNKNOWN;
            }
        }

        int convertMouseButton(uint8_t button) {
            switch (button) {
                case SDL_BUTTON_LEFT:   return 0;
                case SDL_BUTTON_RIGHT:  return 1;
                case SDL_BUTTON_MIDDLE: return 2;
                default:                return 3;
            }
        }

        int keyModifierState() {
            const SDL_Keymod mod = SDL_GetModState();
            int state = 0;
            if (mod & SDL_KMOD_CTRL) state |= Rml::Input::KM_CTRL;
            if (mod & SDL_KMOD_SHIFT) state |= Rml::Input::KM_SHIFT;
            if (mod & SDL_KMOD_ALT) state |= Rml::Input::KM_ALT;
            if (mod & SDL_KMOD_GUI) state |= Rml::Input::KM_META;
            if (mod & SDL_KMOD_CAPS) state |= Rml::Input::KM_CAPSLOCK;
            if (mod & SDL_KMOD_NUM) state |= Rml::Input::KM_NUMLOCK;
            if (mod & SDL_KMOD_SCROLL) state |= Rml::Input::KM_SCROLLLOCK;
            return state;
        }

        bool focusIsTextInput(Rml::Context* context) {
            Rml::Element* focus = context->GetFocusElement();
            while (focus) {
                const Rml::String& tag = focus->GetTagName();
                if (tag == "input" || tag == "textarea") return true;
                if (tag == "body" || tag == "html") return false;
                focus = focus->GetParentNode();
            }
            return false;
        }
    }

    namespace {

        class HeadlessRenderInterface final : public Rml::RenderInterface {
        public:
            Rml::CompiledGeometryHandle CompileGeometry(
                Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override {
                return vertices.empty() || indices.empty() ? 0 : 1;
            }

            void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}

            void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}

            Rml::TextureHandle LoadTexture(Rml::Vector2i&, const Rml::String&) override {
                return 0;
            }

            Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source,
                                               Rml::Vector2i dimensions) override {
                return dimensions.x <= 0 || dimensions.y <= 0 || source.empty() ? 0 : 1;
            }

            void ReleaseTexture(Rml::TextureHandle) override {}

            void EnableScissorRegion(bool) override {}

            void SetScissorRegion(Rml::Rectanglei) override {}
        };

        std::string escapeRmlText(const std::string& text) {
            std::string escaped;
            escaped.reserve(text.size());
            for (const char ch : text) {
                switch (ch) {
                    case '&': escaped += "&amp;"; break;
                    case '<': escaped += "&lt;"; break;
                    case '>': escaped += "&gt;"; break;
                    case '"': escaped += "&quot;"; break;
                    case '\'': escaped += "&#39;"; break;
                    default: escaped += ch; break;
                }
            }
            return escaped;
        }

        class ClickEventListener final : public Rml::EventListener {
        public:
            explicit ClickEventListener(std::function<void()> callback)
                : m_callback(std::move(callback)) {}

            void ProcessEvent(Rml::Event&) override {
                // Copy first: the callback may close the document or clear callbacks, which
                // destroys this listener while ProcessEvent is still on the stack.
                if (auto callback = m_callback) callback();
            }

        private:
            std::function<void()> m_callback;
        };

        std::atomic<RmlUiHost*> activeHost{nullptr};
    }

    struct RmlUiHost::Impl {
        struct ClickEntry {
            uint64_t docId = 0;
            Rml::Element* element = nullptr;
            std::unique_ptr<ClickEventListener> listener;
        };

        render::DiligentRenderer* renderer = nullptr;
        core::package::IPackageSource* packageSource = nullptr;

        RmlFileInterface fileInterface;
        RmlSystemInterface systemInterface;
        std::unique_ptr<RmlRenderInterface> renderInterface;
        std::unique_ptr<Rml::RenderInterface> headlessRenderInterface;

        Rml::Context* context = nullptr;
        std::unordered_map<uint64_t, Rml::ElementDocument*> documents;
        std::unordered_map<uint64_t, ClickEntry> clicks;
        uint64_t nextDocumentId = 1;
        uint64_t nextClickId = 1;
        int width = 1;
        int height = 1;
        bool initialized = false;
        bool inputEnabled = true;
        UiInputMode inputMode = UiInputMode::Passthrough;
        bool debuggerInitialized = false;
        bool debuggerVisible = false;

        Rml::ElementDocument* findDocument(uint64_t docId) const {
            const auto found = documents.find(docId);
            return found == documents.end() ? nullptr : found->second;
        }

        void removeCallbacksForDocument(uint64_t docId) {
            for (auto it = clicks.begin(); it != clicks.end();) {
                if (it->second.docId == docId) {
                    if (it->second.element && it->second.listener)
                        it->second.element->RemoveEventListener("click", it->second.listener.get());
                    it = clicks.erase(it);
                } else {
                    ++it;
                }
            }
        }

        void removeCallbacksUnder(uint64_t docId, const Rml::Element* ancestor) {
            if (!ancestor) return;
            for (auto it = clicks.begin(); it != clicks.end();) {
                if (it->second.docId != docId || !it->second.element) {
                    ++it;
                    continue;
                }
                bool descendant = false;
                for (const Rml::Element* parent = it->second.element->GetParentNode();
                     parent != nullptr; parent = parent->GetParentNode()) {
                    if (parent == ancestor) {
                        descendant = true;
                        break;
                    }
                }
                if (descendant) {
                    if (it->second.listener)
                        it->second.element->RemoveEventListener("click", it->second.listener.get());
                    it = clicks.erase(it);
                } else {
                    ++it;
                }
            }
        }

        bool removeCallback(uint64_t callbackId) {
            const auto it = clicks.find(callbackId);
            if (it == clicks.end()) return false;
            if (it->second.element && it->second.listener)
                it->second.element->RemoveEventListener("click", it->second.listener.get());
            clicks.erase(it);
            return true;
        }

        void clearCallbacks() {
            for (auto& [id, entry] : clicks) {
                if (entry.element && entry.listener)
                    entry.element->RemoveEventListener("click", entry.listener.get());
            }
            clicks.clear();
        }

        void closeDocument(uint64_t docId) {
            const auto found = documents.find(docId);
            if (found == documents.end()) return;
            removeCallbacksForDocument(docId);
            Rml::ElementDocument* document = found->second;
            documents.erase(found);
            if (context) context->UnloadDocument(document);
            else document->Close();
        }

        bool start(render::DiligentRenderer* newRenderer, int newWidth, int newHeight,
                   core::package::IPackageSource* newPackageSource) {
            renderer = newRenderer;
            packageSource = newPackageSource;
            width = newWidth > 0 ? newWidth : 1;
            height = newHeight > 0 ? newHeight : 1;
            fileInterface.setPackageSource(packageSource);

            if (renderer) {
                renderInterface = std::make_unique<RmlRenderInterface>(renderer, width, height);
                Rml::SetRenderInterface(renderInterface.get());
            } else {
                headlessRenderInterface = std::make_unique<HeadlessRenderInterface>();
                Rml::SetRenderInterface(headlessRenderInterface.get());
            }
            Rml::SetFileInterface(&fileInterface);
            Rml::SetSystemInterface(&systemInterface);

            if (!Rml::Initialise()) {
                std::fprintf(stderr, "[RmlUi] Rml::Initialise failed\n");
                if (renderInterface) renderInterface.reset();
                headlessRenderInterface.reset();
                renderer = nullptr;
                packageSource = nullptr;
                return false;
            }

            context = Rml::CreateContext("main", {width, height});
            if (!context) {
                std::fprintf(stderr, "[RmlUi] Failed to create main context\n");
                Rml::Shutdown();
                if (renderInterface) renderInterface.reset();
                headlessRenderInterface.reset();
                renderer = nullptr;
                packageSource = nullptr;
                return false;
            }

            initialized = true;
            return true;
        }

        void stop() {
            if (!initialized) return;
            clearCallbacks();
            documents.clear();
#if PETROL_RMLUI_HAS_DEBUGGER
            if (debuggerInitialized) {
                Rml::Debugger::Shutdown();
                debuggerInitialized = false;
                debuggerVisible = false;
            }
#endif
            if (context) {
                Rml::RemoveContext(context->GetName());
                context = nullptr;
            }
            Rml::Shutdown();
            if (renderInterface) {
                renderInterface->releaseResources();
                renderInterface.reset();
            }
            headlessRenderInterface.reset();
            renderer = nullptr;
            packageSource = nullptr;
            initialized = false;
        }
    };

    RmlUiHost::RmlUiHost()
        : m_impl(std::make_unique<Impl>()) {}

    RmlUiHost::~RmlUiHost() {
        shutdown();
    }

    bool RmlUiHost::init(render::DiligentRenderer* renderer, int width, int height,
                         core::package::IPackageSource* packageSource) {
        if (!renderer) return false;
        if (m_impl->initialized) shutdown();
        if (!m_impl->start(renderer, width, height, packageSource)) return false;
        activeHost.store(this, std::memory_order_release);
        return true;
    }

    bool RmlUiHost::initHeadless(int width, int height,
                                 core::package::IPackageSource* packageSource) {
        if (m_impl->initialized) shutdown();
        if (!m_impl->start(nullptr, width, height, packageSource)) return false;
        activeHost.store(this, std::memory_order_release);
        return true;
    }

    void RmlUiHost::shutdown() {
        if (!m_impl || !m_impl->initialized) return;
        if (activeHost.load(std::memory_order_acquire) == this)
            activeHost.store(nullptr, std::memory_order_release);
        m_impl->stop();
    }

    RmlUiHost* RmlUiHost::active() {
        return activeHost.load(std::memory_order_acquire);
    }

    void RmlUiHost::resize(int width, int height) {
        if (width <= 0 || height <= 0) return;
        m_impl->width = width;
        m_impl->height = height;
        if (m_impl->context)
            m_impl->context->SetDimensions({width, height});
        if (m_impl->renderInterface)
            m_impl->renderInterface->setViewport(width, height);
    }

    uint64_t RmlUiHost::loadDocument(const std::string& path) {
        if (!m_impl->context) return 0;
        auto* document = m_impl->context->LoadDocument(path);
        if (!document) return 0;
        document->Show();
        const uint64_t docId = m_impl->nextDocumentId++;
        m_impl->documents.emplace(docId, document);
        return docId;
    }

    uint64_t RmlUiHost::loadDocumentFromMemory(const std::string& rml) {
        if (!m_impl->context) return 0;
        auto* document = m_impl->context->LoadDocumentFromMemory(rml);
        if (!document) return 0;
        document->Show();
        const uint64_t docId = m_impl->nextDocumentId++;
        m_impl->documents.emplace(docId, document);
        return docId;
    }

    void RmlUiHost::closeDocument(uint64_t docId) {
        if (!m_impl || docId == 0) return;
        m_impl->closeDocument(docId);
    }

    bool RmlUiHost::setElementText(uint64_t docId, const std::string& elementId,
                                   const std::string& text) {
        if (!m_impl) return false;
        auto* document = m_impl->findDocument(docId);
        if (!document) return false;
        auto* element = document->GetElementById(elementId);
        if (!element) return false;
        m_impl->removeCallbacksUnder(docId, element);
        element->SetInnerRML(escapeRmlText(text));
        return true;
    }

    bool RmlUiHost::setElementInnerRml(uint64_t docId, const std::string& elementId,
                                       const std::string& rml) {
        if (!m_impl) return false;
        auto* document = m_impl->findDocument(docId);
        if (!document) return false;
        auto* element = document->GetElementById(elementId);
        if (!element) return false;
        m_impl->removeCallbacksUnder(docId, element);
        element->SetInnerRML(rml);
        return true;
    }

    bool RmlUiHost::setElementVisible(uint64_t docId, const std::string& elementId, bool visible) {
        if (!m_impl) return false;
        auto* document = m_impl->findDocument(docId);
        if (!document) return false;
        auto* element = document->GetElementById(elementId);
        if (!element) return false;
        return element->SetProperty("visibility", visible ? "visible" : "hidden");
    }

    bool RmlUiHost::setElementClass(uint64_t docId, const std::string& elementId,
                                    const std::string& className, bool active) {
        if (!m_impl || className.empty()) return false;
        auto* document = m_impl->findDocument(docId);
        if (!document) return false;
        auto* element = document->GetElementById(elementId);
        if (!element) return false;
        element->SetClass(className, active);
        return true;
    }

    std::string RmlUiHost::getElementValue(uint64_t docId, const std::string& elementId) const {
        if (!m_impl) return {};
        auto* document = m_impl->findDocument(docId);
        if (!document) return {};
        auto* element = document->GetElementById(elementId);
        if (!element) return {};
        if (auto* control = rmlui_dynamic_cast<Rml::ElementFormControl*>(element))
            return control->GetValue();
        return element->GetAttribute<Rml::String>("value", "");
    }

    bool RmlUiHost::setElementValue(uint64_t docId, const std::string& elementId,
                                    const std::string& value) {
        if (!m_impl) return false;
        auto* document = m_impl->findDocument(docId);
        if (!document) return false;
        auto* element = document->GetElementById(elementId);
        if (!element) return false;
        if (auto* control = rmlui_dynamic_cast<Rml::ElementFormControl*>(element)) {
            control->SetValue(value);
            return true;
        }
        element->SetAttribute("value", value);
        return true;
    }

    uint64_t RmlUiHost::onClick(uint64_t docId, const std::string& elementId,
                                std::function<void()> callback) {
        if (!m_impl || !callback) return 0;
        auto* document = m_impl->findDocument(docId);
        if (!document) return 0;
        auto* element = document->GetElementById(elementId);
        if (!element) return 0;

        const uint64_t clickId = m_impl->nextClickId++;
        auto listener = std::make_unique<ClickEventListener>(std::move(callback));
        element->AddEventListener("click", listener.get());
        m_impl->clicks.emplace(clickId, Impl::ClickEntry{docId, element, std::move(listener)});
        return clickId;
    }

    bool RmlUiHost::offClick(uint64_t clickId) {
        if (!m_impl || clickId == 0) return false;
        return m_impl->removeCallback(clickId);
    }

    void RmlUiHost::clearScriptCallbacks() {
        if (!m_impl) return;
        m_impl->clearCallbacks();
    }

    std::size_t RmlUiHost::scriptCallbackCount() const {
        return m_impl ? m_impl->clicks.size() : 0;
    }

    bool RmlUiHost::loadFontFace(const std::string& path, const std::string& family,
                                 bool fallback) {
        if (!m_impl->initialized) return false;
        if (family.empty())
            return Rml::LoadFontFace(path, fallback);
        return Rml::LoadFontFace(path, family, Rml::Style::FontStyle::Normal,
                                 Rml::Style::FontWeight::Auto, fallback);
    }

    bool RmlUiHost::update() {
        if (!m_impl->context) return false;
        return m_impl->context->Update();
    }

    void RmlUiHost::render() {
        if (!m_impl->context) return;
        m_impl->context->Render();
    }

    void RmlUiHost::setInputMode(UiInputMode mode) {
        if (!m_impl) return;
        m_impl->inputMode = mode;
    }

    UiInputMode RmlUiHost::inputMode() const {
        return m_impl ? m_impl->inputMode : UiInputMode::Passthrough;
    }

    void RmlUiHost::setInputEnabled(bool enabled) {
        m_impl->inputEnabled = enabled;
    }

    bool RmlUiHost::inputEnabled() const {
        return m_impl && m_impl->inputEnabled;
    }

    void RmlUiHost::setDebuggerVisible(bool visible) {
        if (!m_impl || !m_impl->context) return;
#if PETROL_RMLUI_HAS_DEBUGGER
        if (visible && !m_impl->debuggerInitialized)
            m_impl->debuggerInitialized = Rml::Debugger::Initialise(m_impl->context);
        if (m_impl->debuggerInitialized) {
            Rml::Debugger::SetVisible(visible);
            m_impl->debuggerVisible = visible;
        }
#else
        (void)visible;
#endif
    }

    bool RmlUiHost::debuggerVisible() const {
        return m_impl && m_impl->debuggerInitialized && m_impl->debuggerVisible;
    }

    bool RmlUiHost::handleSdlEvent(const SDL_Event& event) {
        if (!m_impl->context) return false;

        if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            resize(static_cast<int>(event.window.data1), static_cast<int>(event.window.data2));
            return false;
        }
        if (!m_impl->inputEnabled) return false;

        const UiInputMode mode = m_impl->inputMode;
        if (mode == UiInputMode::Passthrough) return false;
        const bool modal = mode == UiInputMode::Modal;

        Rml::Context* context = m_impl->context;
        const auto mouseConsumed = [&](bool notConsumed) {
            return modal || !notConsumed || context->IsMouseInteracting();
        };
        const auto keyboardConsumed = [&](bool notConsumed) {
            return modal || !notConsumed || focusIsTextInput(context);
        };

        switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION: {
                const bool notConsumed = context->ProcessMouseMove(
                    static_cast<int>(event.motion.x), static_cast<int>(event.motion.y),
                    keyModifierState());
                return mouseConsumed(notConsumed);
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                const bool notConsumed = context->ProcessMouseButtonDown(
                    convertMouseButton(event.button.button), keyModifierState());
                return mouseConsumed(notConsumed);
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                const bool notConsumed = context->ProcessMouseButtonUp(
                    convertMouseButton(event.button.button), keyModifierState());
                return mouseConsumed(notConsumed);
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                const bool notConsumed = context->ProcessMouseWheel(
                    -event.wheel.y, keyModifierState());
                return mouseConsumed(notConsumed);
            }
            case SDL_EVENT_KEY_DOWN: {
                const bool notConsumed = context->ProcessKeyDown(
                    convertKey(event.key.key), keyModifierState());
                if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER)
                    context->ProcessTextInput('\n');
                return keyboardConsumed(notConsumed);
            }
            case SDL_EVENT_KEY_UP: {
                const bool notConsumed = context->ProcessKeyUp(
                    convertKey(event.key.key), keyModifierState());
                return keyboardConsumed(notConsumed);
            }
            case SDL_EVENT_TEXT_INPUT: {
                const bool notConsumed = context->ProcessTextInput(
                    Rml::String(event.text.text));
                return keyboardConsumed(notConsumed);
            }
            case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
                context->ProcessMouseLeave();
                return modal;
            }
            default:
                return false;
        }
    }

    bool RmlUiHost::initialized() const {
        return m_impl && m_impl->initialized;
    }

}
