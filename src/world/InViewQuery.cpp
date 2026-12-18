#include "world/InViewQuery.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/Math/Quaternion.hpp"
#include "render/Camera.hpp"

namespace core {

    namespace {

        // Sphere-vs-frustum test: for each of the camera's six
        // planes it forms `dot(point - planePoint, planeNormal) + radius` and rejects the camera
        // the moment one of them goes negative — so a sphere that pokes into the frustum counts as
        // inside, and radius 0 degenerates to the point test this used to do.
        //
        // The port stores a camera as basis + fov rather than as six planes, so the planes are
        // derived here. The projection constants are the ones `Scene.cpp renderWithCamera` uses,
        // which is the source of truth:
        //   forward = rotation().yAxis()  (engine convention: +Y is forward)
        //   right   = rotation().xAxis(),  up = rotation().zAxis()
        //   t   = tan(fov_rad / 2)                       (fov is vertical, in degrees)
        //   the clip bounds |xc| / (widthMultiplier * t) <= zc and |yc| * aspect / t <= zc give
        //   the side planes' half-angle tangents directly: tanX = widthMultiplier * t,
        //   tanY = t / aspect.
        //
        // The radius has to be measured against NORMALISED plane normals, which the raw clip
        // inequalities are not — hence the cos factors: the signed distance to the right plane is
        // (zc * tanX - xc) / sqrt(1 + tanX^2).
        //
        // Kept in pure core::math (dot products, no Diligent) so this TU links into
        // PetrolEngine.Tests, which does not reliably link Diligent.
        bool sphereInFrustum(const render::Camera& cam, const core::math::Vector3& point,
                             float radius) {
            const core::math::Quaternion rot = cam.rotation();
            const core::math::Vector3 d = point - cam.position();
            const float xc = d.dot(rot.xAxis());   // camera-space right
            const float yc = d.dot(rot.zAxis());   // camera-space up
            const float zc = d.dot(rot.yAxis());   // camera-space forward (+Y)

            const float fovRad = cam.fov() * 3.14159265358979323846f / 180.f;
            const float t = std::tan(fovRad * 0.5f);
            if (t <= 0.f) return false;
            const float tanX = cam.widthMultiplier() * t;
            const float tanY = (cam.aspectRatio() != 0.f) ? t / cam.aspectRatio() : t;
            const float cosX = 1.f / std::sqrt(1.f + tanX * tanX);
            const float cosY = 1.f / std::sqrt(1.f + tanY * tanY);

            return zc - cam.nearRange() + radius >= 0.f
                && cam.farRange() - zc + radius >= 0.f
                && (zc * tanX - xc) * cosX + radius >= 0.f
                && (zc * tanX + xc) * cosX + radius >= 0.f
                && (zc * tanY - yc) * cosY + radius >= 0.f
                && (zc * tanY + yc) * cosY + radius >= 0.f;
        }

    } // namespace

    InViewResult inViewWithOptions(const std::vector<render::Camera*>& cameras,
                                   const core::math::Vector3& point,
                                   float minRange, float radius, float maxRange) {
        float best = std::numeric_limits<float>::max();   // seed with FLT_MAX
        bool  anyCamera = false;
        bool  inAnyFrustum = false;

        for (const render::Camera* cam : cameras) {
            if (!cam) continue;
            anyCamera = true;
            // NOT implemented: the original scales each camera's distance by a per-camera float
            // before taking the minimum. The port's render::Camera has no such field and nothing
            // is known to set it; at 1.0 the multiply is a no-op, so this is faithful for every
            // camera that leaves it alone.
            best = std::min(best, (point - cam->position()).length());
            if (sphereInFrustum(*cam, point, radius)) inAnyFrustum = true;
        }

        InViewResult result;
        if (!anyCamera) return result;   // no cameras => visible=false, distance=0 (not permissive)

        // The distance helper returns `best >= radius ? best - radius : 0`, and BOTH range comparisons
        // downstream read that reduced value — so the subtraction belongs here, not at the call
        // sites.
        result.distance = (best >= radius) ? best - radius : 0.f;
        result.visible = result.distance < minRange
                      || (result.distance < maxRange && inAnyFrustum);
        return result;
    }

}
