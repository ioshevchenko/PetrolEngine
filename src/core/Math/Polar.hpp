#ifndef PETROLENGINE_POLAR_HPP
#define PETROLENGINE_POLAR_HPP
#include "Vector3.hpp"

#include <cmath>

namespace core::math {
    // Spherical coordinate, Z-up: a radius and two angles. The angles are IN DEGREES —
    // the original stores radians internally and converts in its .spin/.pitch getters, but every
    // script that touches a Polar goes through those getters, so degrees is the observable
    // contract and keeping it here avoids a conversion at every boundary.
    //
    // toVector and fromVector must stay exact inverses: fpcameraplayerbase round-trips through
    // that pair (to_polar -> Polar(1, pitch, spin) -> to_vector -> set_look_at) with no
    // Rotation convention in between, so a swapped atan2 mirrors the player's look direction.
    struct Polar {
        float r = 1.f;
        float pitch = 0.f;
        float spin = 0.f;

        Polar() = default;
        Polar(const float r_, const float pitch_, const float spin_) : r(r_), pitch(pitch_), spin(spin_) {}

        [[nodiscard]] Vector3 toVector() const {
            const float cp = std::cos(pitch * kDegToRad);
            return Vector3(r * std::cos(spin * kDegToRad) * cp,
                           r * std::sin(spin * kDegToRad) * cp,
                           r * std::sin(pitch * kDegToRad));
        }

        [[nodiscard]] static Polar fromVector(const Vector3 &v) {
            const float r = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            if (r == 0.f) return Polar(0.f, 0.f, 0.f);
            // Azimuth is measured from +X toward +Y — atan2(y, x), NOT atan2(x, y).
            return Polar(r,
                         std::asin(clampUnit(v.z / r)) * kRadToDeg,
                         std::atan2(v.y, v.x) * kRadToDeg);
        }

        // Like fromVector, but the angles are measured in the orthonormal frame built from
        // `reference` (forward) and `up` rather than the world axes: F=normalize(reference),
        // U'=normalize(up - (up·F)F), R=U'×F. HUDHitDirection uses the resulting spin to aim the
        // damage indicator relative to where the camera is looking.
        [[nodiscard]] static Polar fromVectorWithReference(const Vector3 &self,
                                                           const Vector3 &reference,
                                                           const Vector3 &up) {
            const Vector3 f = safeNormalize(reference);
            const float d = up.x * f.x + up.y * f.y + up.z * f.z;
            const Vector3 u = safeNormalize(Vector3(up.x - d * f.x, up.y - d * f.y, up.z - d * f.z));
            const Vector3 right(u.y * f.z - u.z * f.y,
                                u.z * f.x - u.x * f.z,
                                u.x * f.y - u.y * f.x);

            const float sr = self.x * right.x + self.y * right.y + self.z * right.z;
            const float sf = self.x * f.x + self.y * f.y + self.z * f.z;
            const float su = self.x * u.x + self.y * u.y + self.z * u.z;
            const float r = std::sqrt(sr * sr + sf * sf + su * su);
            if (r < 1e-4f) return Polar(r, 0.f, 0.f);
            return Polar(r,
                         std::asin(clampUnit(su / r)) * kRadToDeg,
                         std::atan2(sr, sf) * kRadToDeg);
        }

    private:
        static constexpr float kDegToRad = 0.01745329252f;
        static constexpr float kRadToDeg = 57.2957795f;

        static float clampUnit(const float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); }

        static Vector3 safeNormalize(const Vector3 &v) {
            const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            if (len < 1e-8f) return Vector3(0.f, 0.f, 0.f);
            const float inv = 1.f / len;
            return Vector3(v.x * inv, v.y * inv, v.z * inv);
        }
    };
}

#endif
