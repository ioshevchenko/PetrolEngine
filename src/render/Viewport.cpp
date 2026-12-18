#include "Viewport.hpp"
#include "Camera.hpp"

namespace render {

    CameraController* Director::makeCamera() {
        static CameraController ctrl;
        return &ctrl;
    }

    PostProcessorEffect* Viewport::setPostProcessorEffect() {
        static PostProcessorEffect ppe;
        return &ppe;
    }
}
