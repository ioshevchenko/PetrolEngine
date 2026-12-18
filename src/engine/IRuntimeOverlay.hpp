#pragma once

namespace core {
    class IRuntimeOverlay {
    public:
        virtual ~IRuntimeOverlay() = default;
        virtual void onStart() = 0;
        virtual void onPostTick(float dt) = 0;
        virtual void onSessionReset() = 0;
        virtual void onShutdown() = 0;
    };
}
