#include "Vector3.hpp"

#include <cmath>
#include <random>
#include <tuple>

#include "Quaternion.hpp"

namespace core::math {
    Vector3::Vector3() : x(0), y(0), z(0) {
    }

    Vector3::Vector3(const float x_, const float y_, const float z_) : x(x_), y(y_), z(z_) {
    }

    Vector3 Vector3::operator+(const Vector3 &rhs) const {
        return {x + rhs.x, y + rhs.y, z + rhs.z};
    }

    Vector3 Vector3::operator*(const float scalar) const {
        return {x * scalar, y * scalar, z * scalar};
    }

    Vector3 Vector3::operator-(const Vector3& b) const {
        return {x - b.x, y - b.y, z - b.z};
    }

    Vector3 operator*(const float d, const Vector3& a) {
        return {a.x * d, a.y * d, a.z * d};
    }

    Vector3 Vector3::operator-() const {
        return {-x, -y, -z};
    }

    float Vector3::dot(const Vector3 &rhs) const {
        return x * rhs.x + y * rhs.y + z * rhs.z;
    }

    float Vector3::length() const {
        return std::sqrt(this->dot(*this));
    }

    Vector3 Vector3::normalize() const {
        const float len = std::sqrt(x * x + y * y + z * z);
        // A zero-length input divided by `len` here is 0/0 = NaN, with no fallback — feeds
        // straight into Quaternion(axis, angle) / Quaternion::vectorRotation, which had a
        // NaN-blind EPSILON guard (see Quaternion.cpp) that let a degenerate axis reach Jolt as a
        // non-normalized quaternion and crash it. Guard here too, at the source.
        if (!(len >= 1e-6f)) return {0.f, 0.f, 0.f};
        return {x / len, y / len, z / len};
    }

    Vector3 Vector3::cross(const Vector3 &rhs) const {
        return {
            y * rhs.z - z * rhs.y,
            z * rhs.x - x * rhs.z,
            x * rhs.y - y * rhs.x
        };
    }

    Vector3 Vector3::rotateWith(const Quaternion &q) const {
        const Vector3 u(q.x, q.y, q.z);
        const float w = q.w;

        const Vector3 uv = u.cross(*this);
        const Vector3 uuv = u.cross(uv);

        return *this + (uv * w + uuv) * 2.0f;
    }

    Vector3 Vector3::operator/(float number) const {
        return {x / number, y / number, z / number};
    }

    std::tuple<float, float, float> Vector3::unpack() const {
        return {x, y, z};
    }

    void Vector3::spread(float angleDeg) {
        const float len = length();
        if (len < 1e-6f || angleDeg <= 0.0f) return;
        static std::random_device rd;
        static std::mt19937 gen(rd());
        static std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        const Vector3 dir(x / len, y / len, z / len);
        Vector3 up(0.0f, 0.0f, 1.0f);
        if (std::abs(dir.z) > 0.999f) up = Vector3(1.0f, 0.0f, 0.0f);
        Vector3 right = dir.cross(up);
        right = right * (1.0f / right.length());
        const Vector3 fwd = right.cross(dir);
        constexpr float kPi = 3.14159265358979323846f;
        const float maxTheta = angleDeg * (kPi / 180.0f);
        const float theta = maxTheta * std::sqrt(unit(gen));
        const float phi = unit(gen) * 2.0f * kPi;
        const float sinT = std::sin(theta), cosT = std::cos(theta);
        const Vector3 deflected = dir * cosT + (right * std::cos(phi) + fwd * std::sin(phi)) * sinT;
        *this = deflected * len;
    }
}
