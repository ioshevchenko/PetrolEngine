#include "test_main.hpp"

#include "rmlui/RmlFileInterface.hpp"
#include "rmlui/RmlSystemInterface.hpp"
#include "rmlui/RmlUiHost.hpp"

#include "core/Package/DirectoryPackageSource.hpp"
#include "core/Package/MountManager.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/RenderInterface.h>

#include <SDL3/SDL_mouse.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace {
    namespace fs = std::filesystem;
    using namespace core::package;

    class TempDirectory {
    public:
        TempDirectory() {
            const auto temp = fs::temp_directory_path();
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            for (unsigned attempt = 0; ; ++attempt) {
                path = temp / ("petrol-rmlui-" + std::to_string(stamp) + "-" + std::to_string(attempt));
                if (fs::create_directory(path)) break;
            }
        }

        ~TempDirectory() {
            std::error_code error;
            fs::remove_all(path, error);
        }

        void write(const fs::path& relative, std::string_view contents) const {
            const auto filePath = path / relative;
            fs::create_directories(filePath.parent_path());
            std::ofstream file(filePath, std::ios::binary);
            if (!file.write(contents.data(), static_cast<std::streamsize>(contents.size())))
                throw std::runtime_error("Could not write RmlUi fixture");
        }

        fs::path path;
    };

    class MockRenderInterface final : public Rml::RenderInterface {
    public:
        Rml::CompiledGeometryHandle CompileGeometry(
            Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override {
            if (vertices.empty() || indices.empty()) return 0;
            const Rml::CompiledGeometryHandle handle = m_nextHandle++;
            m_geometries[handle] = indices.size();
            ++compiledGeometry;
            return handle;
        }

        void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f,
                            Rml::TextureHandle) override {
            if (m_geometries.contains(geometry)) ++renderedGeometry;
        }

        void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override {
            if (m_geometries.erase(geometry) != 0) ++releasedGeometry;
        }

        Rml::TextureHandle LoadTexture(Rml::Vector2i&, const Rml::String&) override {
            return 0;
        }

        Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source,
                                           Rml::Vector2i dimensions) override {
            if (dimensions.x <= 0 || dimensions.y <= 0 || source.empty()) return 0;
            const Rml::TextureHandle handle = m_nextHandle++;
            m_textures[handle] = dimensions;
            ++generatedTextures;
            return handle;
        }

        void ReleaseTexture(Rml::TextureHandle texture) override {
            if (m_textures.erase(texture) != 0) ++releasedTextures;
        }

        void EnableScissorRegion(bool enable) override {
            scissorEnabled = enable;
        }

        void SetScissorRegion(Rml::Rectanglei region) override {
            lastScissor = region;
        }

        size_t compiledGeometry = 0;
        size_t releasedGeometry = 0;
        size_t renderedGeometry = 0;
        size_t generatedTextures = 0;
        size_t releasedTextures = 0;
        bool scissorEnabled = false;
        Rml::Rectanglei lastScissor = Rml::Rectanglei::MakeInvalid();
        size_t activeGeometry() const { return m_geometries.size(); }
        size_t activeTextures() const { return m_textures.size(); }

    private:
        Rml::CompiledGeometryHandle m_nextHandle = 1;
        std::unordered_map<Rml::CompiledGeometryHandle, size_t> m_geometries;
        std::unordered_map<Rml::TextureHandle, Rml::Vector2i> m_textures;
    };

    void sendLeftClick(rmlui::RmlUiHost& host, float x, float y) {
        SDL_Event move{};
        move.type = SDL_EVENT_MOUSE_MOTION;
        move.motion.x = x;
        move.motion.y = y;
        host.handleSdlEvent(move);

        SDL_Event down{};
        down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        down.button.button = SDL_BUTTON_LEFT;
        host.handleSdlEvent(down);

        SDL_Event up{};
        up.type = SDL_EVENT_MOUSE_BUTTON_UP;
        up.button.button = SDL_BUTTON_LEFT;
        host.handleSdlEvent(up);
        host.update();
    }

    constexpr char handleDocumentRml[] = R"RML(
<rml>
    <head>
        <style>
            body { width: 320px; height: 180px; }
            #btn { display: block; position: absolute; left: 0px; top: 0px; width: 100px; height: 40px; }
            #label { display: block; width: 120px; height: 32px; }
        </style>
    </head>
    <body>
        <div id="btn">Click</div>
        <div id="label">initial</div>
    </body>
</rml>
)RML";

    constexpr char inputModeDocumentRml[] = R"RML(
<rml>
    <head>
        <style>
            body { width: 320px; height: 180px; pointer-events: none; }
            #btn { display: block; position: absolute; left: 0px; top: 0px; width: 100px; height: 40px; pointer-events: auto; }
            #passthrough { display: block; position: absolute; left: 120px; top: 0px; width: 100px; height: 40px; pointer-events: none; }
            #input { display: block; position: absolute; left: 0px; top: 60px; width: 120px; height: 30px; pointer-events: auto; }
        </style>
    </head>
    <body>
        <div id="btn">Click</div>
        <div id="passthrough">HUD</div>
        <input id="input" type="text" />
    </body>
</rml>
)RML";

    SDL_Event mouseMoveEvent(float x, float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.x = x;
        event.motion.y = y;
        return event;
    }

    SDL_Event mouseButtonEvent(Uint32 type, Uint8 button) {
        SDL_Event event{};
        event.type = type;
        event.button.button = button;
        return event;
    }

    SDL_Event keyEvent(Uint32 type, SDL_Keycode key) {
        SDL_Event event{};
        event.type = type;
        event.key.key = key;
        return event;
    }

    SDL_Event textInputEvent(const char* text) {
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = text;
        return event;
    }

    std::string readTextFile(const fs::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("Could not read " + path.string());
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
}

TEST_CASE(rmlui_file_interface_reads_local_and_mounted_files) {
    TempDirectory files;
    const std::string mountedContents = "<rml><body/></rml>";
    files.write("ModName/ui/panel.rml", mountedContents);
    files.write("local.txt", "local-file-contents");

    MountManager mounts(PackageFormat::Directory);
    CHECK(mounts.mount("overlay",
        std::make_shared<DirectoryPackageSource>(files.path, DirectoryPackageSource::Layout::ModOverrides),
        100));

    rmlui::RmlFileInterface fileInterface(&mounts);

    // Explicit mount:// lookup.
    {
        const auto handle = fileInterface.Open("mount://ui/panel.rml");
        CHECK(handle != 0);
        if (handle) {
            CHECK_EQ(fileInterface.Length(handle), mountedContents.size());
            std::string data(mountedContents.size(), '\0');
            CHECK_EQ(fileInterface.Read(data.data(), data.size(), handle), mountedContents.size());
            CHECK_EQ(data, mountedContents);
            CHECK_EQ(fileInterface.Tell(handle), mountedContents.size());
            CHECK(fileInterface.Seek(handle, 0, SEEK_SET));
            CHECK_EQ(fileInterface.Tell(handle), size_t{0});
            fileInterface.Close(handle);
        }
    }

    // Plain relative path falls back to the package source when no local file exists.
    {
        Rml::String contents;
        CHECK(fileInterface.LoadFile("ui/panel.rml", contents));
        CHECK_EQ(contents, mountedContents);
    }

    // Local filesystem still works independently of mounts.
    {
        const auto localPath = (files.path / "local.txt").u8string();
        const std::string localPathString(localPath.begin(), localPath.end());
        Rml::String contents;
        CHECK(fileInterface.LoadFile(localPathString, contents));
        CHECK_EQ(contents, std::string("local-file-contents"));
    }

    // Explicit mount id URI (mount://<id>/<path>) resolves that mount.
    {
        Rml::String contents;
        CHECK(fileInterface.LoadFile("mount://overlay/ui/panel.rml", contents));
        CHECK_EQ(contents, mountedContents);
    }

    // Unknown assets fail cleanly.
    {
        CHECK_EQ(fileInterface.Open("mount://ui/missing.rml"), Rml::FileHandle{0});
        CHECK_EQ(fileInterface.Open("ui/missing.rml"), Rml::FileHandle{0});
        CHECK_EQ(fileInterface.Open("mount://overlay/ui/missing.rml"), Rml::FileHandle{0});
        CHECK_EQ(fileInterface.Open("mount://overlay/../ui/panel.rml"), Rml::FileHandle{0});
        CHECK_EQ(fileInterface.Open("mount://missing_mount/ui/panel.rml"), Rml::FileHandle{0});
    }
}

TEST_CASE(rmlui_explicit_mount_uri_does_not_fall_back_to_other_mount) {
    TempDirectory firstFiles;
    TempDirectory secondFiles;
    firstFiles.write("ui/panel.rml", "first");
    secondFiles.write("ui/panel.rml", "second");

    MountManager mounts(PackageFormat::Directory);
    CHECK(mounts.mount("first", std::make_shared<DirectoryPackageSource>(
        firstFiles.path, DirectoryPackageSource::Layout::RootRelative), 0));
    CHECK(mounts.mount("second", std::make_shared<DirectoryPackageSource>(
        secondFiles.path, DirectoryPackageSource::Layout::RootRelative), 100));
    rmlui::RmlFileInterface fileInterface(&mounts);

    Rml::String contents;
    CHECK(fileInterface.LoadFile("mount://first/ui/panel.rml", contents));
    CHECK_EQ(contents, std::string("first"));
    CHECK(fileInterface.LoadFile("mount://second/ui/panel.rml", contents));
    CHECK_EQ(contents, std::string("second"));
    CHECK(!fileInterface.LoadFile("mount://first/ui/other.rml", contents));
    CHECK(!fileInterface.LoadFile("mount://first/../../escape.rml", contents));
}

TEST_CASE(rmlui_document_lifecycle_with_mock_renderer) {
    TempDirectory files;
    const std::string documentRml = R"RML(
<rml>
    <head>
        <style>
            body { width: 320px; height: 180px; background-color: #112233; }
            #label { display: block; width: 120px; height: 32px; background-color: #cc4422; }
        </style>
    </head>
    <body>
        <div id="label">initial</div>
    </body>
</rml>
)RML";
    files.write("ModName/ui/test.rml", documentRml);

    MountManager mounts(PackageFormat::Directory);
    CHECK(mounts.mount("overlay",
        std::make_shared<DirectoryPackageSource>(files.path, DirectoryPackageSource::Layout::ModOverrides),
        100));

    MockRenderInterface renderInterface;
    rmlui::RmlSystemInterface systemInterface;
    rmlui::RmlFileInterface fileInterface(&mounts);

    Rml::SetFileInterface(&fileInterface);
    Rml::SetRenderInterface(&renderInterface);
    Rml::SetSystemInterface(&systemInterface);

    CHECK(Rml::Initialise());
    Rml::Context* context = Rml::CreateContext("rmlui_test", {320, 180});
    CHECK(context != nullptr);

    if (context) {
        Rml::ElementDocument* document = context->LoadDocument("mount://ui/test.rml");
        CHECK(document != nullptr);
        if (document) {
            document->Show();
            Rml::Element* label = document->GetElementById("label");
            CHECK(label != nullptr);
            if (label) {
                CHECK_EQ(label->GetInnerRML(), std::string("initial"));
                label->SetInnerRML(
                    "<div id=\"inner\" style=\"width: 40px; height: 20px; "
                    "background-color: #ffffff;\"></div>");
                CHECK(!label->GetInnerRML().empty());
                CHECK(label->GetElementById("inner") != nullptr);
            }

            CHECK(context->Update());
            CHECK(context->Render());
            CHECK(renderInterface.compiledGeometry > 0);
            CHECK(renderInterface.renderedGeometry > 0);
            CHECK(renderInterface.scissorEnabled == false ||
                  renderInterface.lastScissor.Valid());
        }
    }

    Rml::Shutdown();

    CHECK_EQ(renderInterface.activeGeometry(), size_t{0});
    CHECK_EQ(renderInterface.activeTextures(), size_t{0});
}

TEST_CASE(rmlui_host_handle_api_and_callback_cleanup) {
    rmlui::RmlUiHost host;
    CHECK(host.initHeadless(320, 180));
    CHECK_EQ(rmlui::RmlUiHost::active(), &host);
    CHECK(host.inputMode() == rmlui::UiInputMode::Passthrough);
    host.setInputMode(rmlui::UiInputMode::Interactive);

    const uint64_t docId = host.loadDocumentFromMemory(handleDocumentRml);
    CHECK(docId != 0);
    CHECK(host.setElementText(docId, "label", "safe <text> & more"));
    CHECK(host.setElementText(docId, "label", "updated"));
    CHECK(!host.setElementText(docId, "missing", "ignored"));
    CHECK(host.setElementVisible(docId, "label", false));
    CHECK(host.setElementVisible(docId, "label", true));
    CHECK(!host.setElementVisible(docId, "missing", true));

    int clicks = 0;
    const uint64_t callbackId = host.onClick(docId, "btn", [&clicks] { ++clicks; });
    CHECK(callbackId != 0);
    CHECK_EQ(host.scriptCallbackCount(), size_t{1});
    host.update();
    sendLeftClick(host, 10.f, 10.f);
    CHECK_EQ(clicks, 1);

    int removedClicks = 0;
    const uint64_t removedId = host.onClick(docId, "btn", [&removedClicks] { ++removedClicks; });
    CHECK(removedId != 0);
    CHECK_EQ(host.scriptCallbackCount(), size_t{2});
    CHECK(host.offClick(removedId));
    CHECK(!host.offClick(removedId));
    CHECK_EQ(host.scriptCallbackCount(), size_t{1});
    host.update();
    sendLeftClick(host, 10.f, 10.f);
    CHECK_EQ(clicks, 2);
    CHECK_EQ(removedClicks, 0);

    host.closeDocument(docId);
    CHECK_EQ(host.scriptCallbackCount(), size_t{0});
    sendLeftClick(host, 10.f, 10.f);
    CHECK_EQ(clicks, 2);
    CHECK_EQ(removedClicks, 0);

    const uint64_t otherDoc = host.loadDocumentFromMemory(handleDocumentRml);
    CHECK(otherDoc != 0);
    CHECK(host.onClick(otherDoc, "btn", [&clicks] { ++clicks; }) != 0);
    CHECK_EQ(host.scriptCallbackCount(), size_t{1});
    host.clearScriptCallbacks();
    CHECK_EQ(host.scriptCallbackCount(), size_t{0});
    host.closeDocument(otherDoc);

    host.shutdown();
    CHECK_EQ(rmlui::RmlUiHost::active(), nullptr);
}

TEST_CASE(rmlui_host_input_modes) {
    rmlui::RmlUiHost host;
    CHECK(host.initHeadless(320, 180));
    CHECK(host.inputMode() == rmlui::UiInputMode::Passthrough);

    const uint64_t docId = host.loadDocumentFromMemory(inputModeDocumentRml);
    CHECK(docId != 0);
    host.update();

    int clicks = 0;
    CHECK(host.onClick(docId, "btn", [&clicks] { ++clicks; }) != 0);

    // Passthrough: no event is consumed and click callbacks never see input.
    CHECK(!host.handleSdlEvent(mouseMoveEvent(10.f, 10.f)));
    CHECK(!host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT)));
    CHECK(!host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT)));
    CHECK(!host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDLK_A)));
    CHECK(!host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_UP, SDLK_A)));
    CHECK(!host.handleSdlEvent(textInputEvent("a")));
    CHECK_EQ(clicks, 0);

    // Modal: mouse and keyboard events are always consumed, even outside the UI.
    host.setInputMode(rmlui::UiInputMode::Modal);
    CHECK(host.inputMode() == rmlui::UiInputMode::Modal);
    CHECK(host.handleSdlEvent(mouseMoveEvent(250.f, 150.f)));
    CHECK(host.handleSdlEvent(mouseMoveEvent(10.f, 10.f)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT)));
    CHECK_EQ(clicks, 1);
    CHECK(host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDLK_A)));
    CHECK(host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_UP, SDLK_A)));
    CHECK(host.handleSdlEvent(textInputEvent("a")));
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.y = 1.f;
    CHECK(host.handleSdlEvent(wheel));
    SDL_Event leave{};
    leave.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    CHECK(host.handleSdlEvent(leave));

    // Interactive: consumed only while a hit-testable element is hovered or an input has focus.
    host.setInputMode(rmlui::UiInputMode::Interactive);
    CHECK(host.inputMode() == rmlui::UiInputMode::Interactive);
    CHECK(!host.handleSdlEvent(mouseMoveEvent(250.f, 150.f)));
    CHECK(!host.handleSdlEvent(mouseMoveEvent(150.f, 20.f))); // pointer-events: none
    CHECK(host.handleSdlEvent(mouseMoveEvent(10.f, 10.f)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT)));
    CHECK_EQ(clicks, 2);
    CHECK(!host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDLK_A)));

    CHECK(host.handleSdlEvent(mouseMoveEvent(30.f, 70.f)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT)));
    CHECK(host.handleSdlEvent(mouseButtonEvent(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT)));
    host.update();
    CHECK(host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_DOWN, SDLK_A)));
    CHECK(host.handleSdlEvent(textInputEvent("a")));
    CHECK(host.handleSdlEvent(keyEvent(SDL_EVENT_KEY_UP, SDLK_A)));
    CHECK(!host.handleSdlEvent(mouseMoveEvent(250.f, 150.f)));

    host.shutdown();
}

TEST_CASE(rmlui_debug_overlay_resources_load) {
    const fs::path overlayDir =
        fs::path(__FILE__).parent_path().parent_path() / "src" / "csharp" / "managed" / "Petrol.DebugOverlay";
    std::string rml = readTextFile(overlayDir / "DebugOverlay.rml");
    const std::string rcss = readTextFile(overlayDir / "DebugOverlay.rcss");
    const std::string marker = "/*__RCSS__*/";
    const auto position = rml.find(marker);
    CHECK(position != std::string::npos);
    if (position != std::string::npos) rml.replace(position, marker.size(), rcss);

    rmlui::RmlUiHost host;
    CHECK(host.initHeadless(1280, 720));
    const uint64_t docId = host.loadDocumentFromMemory(rml);
    CHECK(docId != 0);
    CHECK(host.setElementText(docId, "stats", "FPS 60.0 | 16.67 ms"));
    CHECK(host.setElementText(docId, "coords", "Camera X 1.00 Y 2.00 Z 3.00"));
    CHECK(host.setElementText(docId, "objects", "Objects 2"));
    CHECK(host.setElementText(docId, "hint", "[F1] Inspector  [F2] Profiler"));
    CHECK(host.setElementVisible(docId, "topbar", true));
    CHECK(host.setElementVisible(docId, "left_dock", true));
    CHECK(host.setElementVisible(docId, "right_dock", true));
    CHECK(host.setElementVisible(docId, "mounts_panel", true));
    CHECK(host.setElementVisible(docId, "profiler_panel", true));
    CHECK(host.setElementClass(docId, "profiler_panel", "docked", true));
    CHECK(host.setElementValue(docId, "scene_search", "civilian"));
    CHECK_EQ(host.getElementValue(docId, "scene_search"), "civilian");
    CHECK(host.setElementValue(docId, "scene_search", ""));
    CHECK_EQ(host.getElementValue(docId, "scene_search"), "");
    CHECK(host.setElementText(docId, "prof_frame", "Frame 1.00 / 2.00 / 3.00 ms"));
    CHECK(host.setElementInnerRml(
        docId, "prof_list",
        "<div class=\"prof-row\"><span class=\"prof-col-name\">Engine::update</span>"
        "<span class=\"prof-col-vals\">1.00 / 2.00 / 3.00  x4</span></div>"));
    CHECK(host.setElementVisible(docId, "prof_more", true));
    CHECK(host.setElementText(docId, "prof_more", "... +3 more"));
    CHECK(host.setElementInnerRml(
        docId, "mounts_list",
        "<div class=\"row\"><span class=\"row-label\">Sample Mode [sample]</span>"
        "<span id=\"mount_btn_0\" class=\"btn\">Disable</span></div>"));
    CHECK(host.onClick(docId, "mount_btn_0", [] {}) != 0);
    CHECK_EQ(host.scriptCallbackCount(), 1u);
    CHECK(host.setElementInnerRml(
        docId, "mounts_list",
        "<div class=\"empty-note\">No installed mounts</div>"));
    CHECK_EQ(host.scriptCallbackCount(), 0u);
    CHECK(host.setElementText(docId, "object_name", "civilian"));
    CHECK(host.setElementText(docId, "object_meshes", "3"));
    CHECK(host.setElementInnerRml(
        docId, "anim_segments",
        "<div class=\"seg-row\">base: idle  1.00s x1.0 [L]</div>"));
    CHECK(host.setElementValue(docId, "anim_redirect", "idle"));
    CHECK_EQ(host.getElementValue(docId, "anim_redirect"), "idle");
    CHECK(host.setElementInnerRml(
        docId, "redirects_list",
        "<span id=\"redir_0\" class=\"redir-chip\">idle</span>"));
    CHECK(host.setElementInnerRml(
        docId, "vars_list",
        "<div class=\"var-row\"><span class=\"var-name\">cbt</span><span class=\"var-val\">1.00</span></div>"));
    CHECK(host.setElementText(docId, "object_pos", "1.00, 2.00, 3.00"));
    CHECK(host.setElementValue(docId, "edit_pos_x", "1.00"));
    CHECK(host.setElementValue(docId, "edit_pos_y", "2.00"));
    CHECK(host.setElementValue(docId, "edit_pos_z", "3.00"));
    CHECK_EQ(host.getElementValue(docId, "edit_pos_x"), "1.00");
    CHECK(host.setElementText(docId, "object_rot", "0.00, 0.00, 0.00, 1.00"));
    CHECK(host.setElementText(docId, "object_nodes_count", "4"));
    CHECK(host.setElementText(docId, "page_info", "1/1 (2)"));
    CHECK(host.setElementInnerRml(
        docId, "objects_list",
        "<div class=\"tree-row\"><span id=\"obj_exp_0\" class=\"tree-exp\">v</span>"
        "<span id=\"obj_row_0\" class=\"tree-lbl\">civilian [3]</span></div>"
        "<div id=\"tnode_0\" class=\"node-tree-row\">  [V] root_point</div>"));
    CHECK(host.setElementInnerRml(
        docId, "states_list",
        "<div id=\"state_row_0\" class=\"state-row\">idle</div>"));
    CHECK(host.setElementClass(docId, "obj_row_0", "selected", true));
    CHECK(host.setElementClass(docId, "comp_renderer", "collapsed", false));
    CHECK(host.setElementClass(docId, "comp_animator", "collapsed", false));
    CHECK(!host.setElementClass(docId, "obj_row_0", "", true));
    CHECK(!host.setElementClass(docId, "missing_id", "selected", true));
    CHECK(host.setElementText(docId, "reload_btn", "Reload C#"));
    CHECK(host.update());

    host.setInputMode(rmlui::UiInputMode::Interactive);
    CHECK(host.setElementVisible(docId, "right_dock", false));
    CHECK(host.update());
    CHECK(host.setElementVisible(docId, "right_dock", true));
    CHECK(host.setElementVisible(docId, "insp_empty", false));
    CHECK(host.setElementVisible(docId, "insp_body", true));
    CHECK(host.update());

    int focusClicks = 0;
    int nudgeClicks = 0;
    CHECK(host.onClick(docId, "act_focus", [&] { ++focusClicks; }) != 0);
    CHECK(host.onClick(docId, "pos_x_p", [&] { ++nudgeClicks; }) != 0);
    for (int y = 40; y <= 280 && (focusClicks == 0 || nudgeClicks == 0); y += 6) {
        for (int x = 885; x <= 1180 && (focusClicks == 0 || nudgeClicks == 0); x += 8) {
            sendLeftClick(host, static_cast<float>(x), static_cast<float>(y));
        }
    }
    CHECK(focusClicks >= 1);
    CHECK(nudgeClicks >= 1);

    std::string manyStates;
    for (int i = 0; i < 32; ++i) {
        manyStates += "<div id=\"state_row_" + std::to_string(i) + "\" class=\"state-row\">state_" + std::to_string(i) + "</div>";
    }
    CHECK(host.setElementInnerRml(docId, "states_list", manyStates));
    CHECK(host.update());

    focusClicks = 0;
    nudgeClicks = 0;
    for (int y = 40; y <= 280 && (focusClicks == 0 || nudgeClicks == 0); y += 6) {
        for (int x = 885; x <= 1180 && (focusClicks == 0 || nudgeClicks == 0); x += 8) {
            sendLeftClick(host, static_cast<float>(x), static_cast<float>(y));
        }
    }
    CHECK(focusClicks >= 1);
    CHECK(nudgeClicks >= 1);

    host.shutdown();
}
