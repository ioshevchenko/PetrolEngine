#pragma once

#include <filesystem>
#include <memory>

namespace csharp {
    class CSharpHost {
    public:
        explicit CSharpHost(std::filesystem::path runtimeDirectory);
        ~CSharpHost();

        void setStorageRoot(std::filesystem::path storageRoot);
        void start(const std::filesystem::path& assembly);
        [[nodiscard]] bool reloadAssembly();
        void processReloadRequest();
        void advanceFixedUpdates(float dt);
        void update(float dt);
        void lateUpdate(float dt);
        void sessionReset();
        void shutdown();
        [[nodiscard]] bool quitRequested() const;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
