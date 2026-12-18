#ifndef PETROLENGINE_VECTOR3_H
#define PETROLENGINE_VECTOR3_H
#include <tuple>

namespace core::math {
    struct Quaternion;

    struct Vector3 {
        float x;
        float y;
        float z;

        Vector3();

        Vector3(float x_, float y_, float z_);

        Vector3 operator+(const Vector3 &rhs) const;

        Vector3 operator*(float scalar) const;

        Vector3 operator-(const Vector3 &b) const;

        friend Vector3 operator*(float d, const Vector3 &a);

        Vector3 operator-() const;

        [[nodiscard]] float dot(const Vector3 &rhs) const;

        [[nodiscard]] float length() const;

        [[nodiscard]] Vector3 normalize() const;

        [[nodiscard]] Vector3 cross(const Vector3 &rhs) const;
        [[nodiscard]] Vector3 rotateWith(const Quaternion& q) const;

        Vector3 operator/(float x) const;

        [[nodiscard]] std::tuple<float, float, float> unpack() const;

        // In-place: randomly deflects this vector off its own direction by up to `angleDeg`,
        // preserving length (weapon accuracy cones, bullet-hit-normal randomization).
        // Deflection axis is uniform around the vector; deflection
        // magnitude is sqrt-distributed so results land uniformly over the cone's area rather than
        // bunching toward the center.
        void spread(float angleDeg);
    };
}

#endif
