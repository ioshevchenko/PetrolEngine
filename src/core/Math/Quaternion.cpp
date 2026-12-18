#include "Quaternion.hpp"

#include <cmath>
#include <format>
#include <numbers>

namespace core::math {

    constexpr float DEG2RAD = std::numbers::pi_v<float> / 180.0f;
    constexpr float RAD2DEG = 180.0f / std::numbers::pi_v<float>;
    constexpr float EPSILON = 1e-6f;

    Quaternion::Quaternion()
        : x(0.0f), y(0.0f), z(0.0f), w(1.0f) {}

    Quaternion::Quaternion(float x, float y, float z, float w)
        : x(x), y(y), z(z), w(w) {}

    Quaternion::Quaternion(float yaw, float pitch, float roll) {
        *this = fromEuler(yaw, pitch, roll);
    }

    // Build the rotation whose axes ARE v1/v2/v3, i.e. the exact inverse of xAxis()/yAxis()/zAxis().
    //
    // Every antisymmetric term below used to carry the opposite sign, which made this constructor
    // return the CONJUGATE — the inverse rotation. It went unnoticed because the inverse of the
    // identity is the identity, and almost all level geometry is axis-aligned: walls, floors and
    // crates looked perfect. Anything genuinely tilted did not. A staircase got its collision
    // mirrored about its own axis, so the colliders ran across the flight instead of along it, and
    // the character could not climb it.
    //
    // The accessors define the convention: xAxis() returns (R00,R10,R20), i.e. column 0, so the
    // matrix being decomposed here is the one whose COLUMNS are v1,v2,v3:
    //     R00=v1.x R01=v2.x R02=v3.x
    //     R10=v1.y R11=v2.y R12=v3.y
    //     R20=v1.z R21=v2.z R22=v3.z
    // The signs follow from that directly; keep the two in step if either is ever touched.
    Quaternion::Quaternion(Vector3 v1, Vector3 v2, Vector3 v3) {
        const float trace = v1.x + v2.y + v3.z;

        if (trace > 0.0f) {
            float s = 0.5f / std::sqrt(trace + 1.0f);
            w = 0.25f / s;
            x = (v2.z - v3.y) * s;   // (R21 - R12)
            y = (v3.x - v1.z) * s;   // (R02 - R20)
            z = (v1.y - v2.x) * s;   // (R10 - R01)
        } else if (v1.x > v2.y && v1.x > v3.z) {
            float s = 2.0f * std::sqrt(1.0f + v1.x - v2.y - v3.z);
            w = (v2.z - v3.y) / s;   // (R21 - R12)
            x = 0.25f * s;
            y = (v1.y + v2.x) / s;   // (R10 + R01)
            z = (v1.z + v3.x) / s;   // (R20 + R02)
        } else if (v2.y > v3.z) {
            float s = 2.0f * std::sqrt(1.0f + v2.y - v1.x - v3.z);
            w = (v3.x - v1.z) / s;   // (R02 - R20)
            x = (v1.y + v2.x) / s;   // (R10 + R01)
            y = 0.25f * s;
            z = (v2.z + v3.y) / s;   // (R21 + R12)
        } else {
            float s = 2.0f * std::sqrt(1.0f + v3.z - v1.x - v2.y);
            w = (v1.y - v2.x) / s;   // (R10 - R01)
            x = (v1.z + v3.x) / s;   // (R20 + R02)
            y = (v2.z + v3.y) / s;   // (R21 + R12)
            z = 0.25f * s;
        }

        *this = normalized();
    }

    Quaternion::Quaternion(Vector3 axis, float angle) {
        float halfAngle = angle * 0.5f;
        float s = std::sin(halfAngle);
        Vector3 n = axis.normalize();
        x = n.x * s;
        y = n.y * s;
        z = n.z * s;
        w = std::cos(halfAngle);
    }

    Quaternion Quaternion::fromEuler(const Vector3& eulerDegrees) {
        return fromEuler(eulerDegrees.x, eulerDegrees.y, eulerDegrees.z);
    }

    Quaternion Quaternion::fromEuler(float yaw, float pitch, float roll) {
        const float hy = yaw   * DEG2RAD * 0.5f;
        const float hp = pitch * DEG2RAD * 0.5f;
        const float hr = roll  * DEG2RAD * 0.5f;

        const float sz = std::sin(hy), cz = std::cos(hy);
        const float sx = std::sin(hp), cx = std::cos(hp);
        const float sy = std::sin(hr), cy = std::cos(hr);

        // Yaw/pitch/roll convention: Rz(yaw) * Rx(pitch) * Ry(roll)
        return {
            cz * sx * cy - sz * cx * sy,  // x
            cz * cx * sy + sz * sx * cy,  // y
            cz * sx * sy + sz * cx * cy,  // z
            cz * cx * cy - sz * sx * sy   // w
        };
    }

    Quaternion Quaternion::lookAt(const Vector3& direction, const Vector3& up) {
        Vector3 forward = direction.normalize();
        Vector3 right = forward.cross(up).normalize();
        Vector3 correctedUp = right.cross(forward);

        // The axes go in directly: X = right, Y = forward (this engine's forward axis), Z = up.
        // This used to pass them transposed, which — like the bone-attachment site in Scene.cpp —
        // existed only to cancel the sign error in Quaternion(v1,v2,v3). With that constructor
        // fixed the transpose inverts the camera instead, which threw the framing off (the
        // inventory character drifted off-centre and out of frame).
        return Quaternion(right, forward, correctedUp);
    }

    Quaternion Quaternion::vectorRotation(const Vector3& from, const Vector3& to) {
        Vector3 a = from.normalize();
        Vector3 b = to.normalize();

        float d = a.dot(b);

        if (d >= 1.0f - EPSILON) {
            return identity();
        }

        if (d <= -1.0f + EPSILON) {
            // 180° — найти перпендикулярную ось
            Vector3 axis = Vector3(1, 0, 0).cross(a);
            if (axis.length() < EPSILON) {
                axis = Vector3(0, 1, 0).cross(a);
            }
            axis = axis.normalize();
            return {axis.x, axis.y, axis.z, 0.0f};
        }

        Vector3 c = a.cross(b);
        float s = std::sqrt((1.0f + d) * 2.0f);
        float invS = 1.0f / s;

        return Quaternion(
            c.x * invS,
            c.y * invS,
            c.z * invS,
            s * 0.5f
        ).normalized();
    }

    Quaternion Quaternion::identity() {
        return {0, 0, 0, 1};
    }

    // yaw/pitch/roll are the EXACT inverse of fromEuler's Rz(yaw)*Rx(pitch)*Ry(roll) convention, so
    // fromEuler(q.yaw(), q.pitch(), q.roll()) reproduces q (and its forward/Y axis) exactly. The
    // previous formulas were a different, inconsistent convention: for a pure yaw (Z) rotation yaw()
    // returned 0, so the round-trip collapsed the heading to (0,1,0). PlayerCamera:set_rotation
    // recomputes the camera's cached forward via that round-trip (set_yaw_pitch_roll(rot:yaw/pitch/
    // roll) -> :y()), so walking used a forward that ignored yaw while the rendered view (aimed
    // directly from rot:y()) was correct — i.e. movement went the wrong way relative to the camera.
    float Quaternion::yaw() const {
        return std::atan2(2.0f * (w * z - x * y), 1.0f - 2.0f * (x * x + z * z)) * RAD2DEG;
    }

    float Quaternion::pitch() const {
        float sinPitch = 2.0f * (w * x + y * z);
        if (std::abs(sinPitch) >= 1.0f) {
            return std::copysign(90.0f, sinPitch);
        }
        return std::asin(sinPitch) * RAD2DEG;
    }

    float Quaternion::roll() const {
        return std::atan2(2.0f * (w * y - x * z), 1.0f - 2.0f * (x * x + y * y)) * RAD2DEG;
    }

    Vector3 Quaternion::xyz() const {
        return {yaw(), pitch(), roll()};
    }

    Vector3 Quaternion::yawPitchRoll() const {
        return xyz();
    }

    Vector3 Quaternion::xAxis() const {
        return {
            1.0f - 2.0f * (y * y + z * z),
            2.0f * (x * y + w * z),
            2.0f * (x * z - w * y)
        };
    }

    Vector3 Quaternion::yAxis() const {
        return {
            2.0f * (x * y - w * z),
            1.0f - 2.0f * (x * x + z * z),
            2.0f * (y * z + w * x)
        };
    }

    Vector3 Quaternion::zAxis() const {
        return {
            2.0f * (x * z + w * y),
            2.0f * (y * z - w * x),
            1.0f - 2.0f * (x * x + y * y)
        };
    }

    Quaternion Quaternion::inverse() const {
        float lenSq = lengthSq();
        // NaN-safe: `lenSq < EPSILON` is FALSE for NaN (all IEEE754 comparisons with NaN are
        // false), so a NaN quaternion — e.g. from Quaternion(v1,v2,v3) decomposing a non-
        // orthonormal (skewed/degenerate) basis, whose sqrt() can go negative — would sail past a
        // plain `<` guard undetected and propagate all the way to Jolt, which crashes on it
        // (SetPositionAndRotationInternal / Quat::operator*). Negating the guard catches both
        // "too small" and "not comparable" (NaN) in one check.
        if (!(lenSq >= EPSILON)) return identity();
        float invLen = 1.0f / lenSq;
        return {-x * invLen, -y * invLen, -z * invLen, w * invLen};
    }

    Quaternion Quaternion::normalized() const {
        float len = length();
        // See inverse() above: NaN-safe guard (`!(len >= EPSILON)` catches NaN; `len < EPSILON`
        // does not).
        if (!(len >= EPSILON)) return identity();
        float inv = 1.0f / len;
        return {x * inv, y * inv, z * inv, w * inv};
    }

    float Quaternion::length() const {
        return std::sqrt(lengthSq());
    }

    float Quaternion::lengthSq() const {
        return x * x + y * y + z * z + w * w;
    }

    float Quaternion::dot(const Quaternion& other) const {
        return x * other.x + y * other.y + z * other.z + w * other.w;
    }

    Quaternion Quaternion::slerp(const Quaternion& other, float t) const {
        Quaternion b = other;
        float d = dot(b);

        if (d < 0.0f) {
            b = -b;
            d = -d;
        }

        if (d > 1.0f - EPSILON) {
            return Quaternion(
                x + t * (b.x - x),
                y + t * (b.y - y),
                z + t * (b.z - z),
                w + t * (b.w - w)
            ).normalized();
        }

        float theta = std::acos(d);
        float sinTheta = std::sin(theta);
        float wa = std::sin((1.0f - t) * theta) / sinTheta;
        float wb = std::sin(t * theta) / sinTheta;

        return Quaternion(
            x * wa + b.x * wb,
            y * wa + b.y * wb,
            z * wa + b.z * wb,
            w * wa + b.w * wb
        ).normalized();
    }

    Quaternion Quaternion::difference(const Quaternion& other) const {
        return other * inverse();
    }

    Vector3 Quaternion::rotate(const Vector3& v) const {
        Vector3 qv(x, y, z);
        Vector3 t = qv.cross(v) * 2.0f;
        return v + t * w + qv.cross(t);
    }


    Quaternion Quaternion::operator+(const Quaternion& rhs) const {
        return {x + rhs.x, y + rhs.y, z + rhs.z, w + rhs.w};
    }

    Quaternion Quaternion::operator-(const Quaternion& rhs) const {
        return {x - rhs.x, y - rhs.y, z - rhs.z, w - rhs.w};
    }

    Quaternion Quaternion::operator*(const Quaternion& rhs) const {
        return {
            w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
            w * rhs.y - x * rhs.z + y * rhs.w + z * rhs.x,
            w * rhs.z + x * rhs.y - y * rhs.x + z * rhs.w,
            w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z
        };
    }

    Vector3 Quaternion::operator*(const Vector3& v) const {
        return rotate(v);
    }

    Quaternion Quaternion::operator*(float scalar) const {
        return {x * scalar, y * scalar, z * scalar, w * scalar};
    }

    Quaternion Quaternion::operator-() const {
        return {-x, -y, -z, -w};
    }

    bool Quaternion::operator==(const Quaternion& rhs) const {
        return std::abs(dot(rhs)) > 1.0f - EPSILON;
    }

    std::string Quaternion::toString() const {
        return std::format("({:.4f}, {:.4f}, {:.4f}, {:.4f})", x, y, z, w);
    }

    Quaternion Quaternion::rotationDifference(const Quaternion& from, const Quaternion& to) {
        return to * from.inverse();
    }

    Quaternion Quaternion::lookAt2(const Vector3& from, const Vector3& to, const Vector3& up) {
        Vector3 dir = (to - from).normalize();
        return lookAt(dir, up);
    }
}