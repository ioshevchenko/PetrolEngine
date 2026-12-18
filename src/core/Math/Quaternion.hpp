#ifndef PETROLENGINE_QUATERNION_HPP
#define PETROLENGINE_QUATERNION_HPP

#include "Vector3.hpp"
#include <string>

namespace core::math {
    struct Quaternion {
        float x, y, z, w;

        Quaternion();
        Quaternion(float x, float y, float z, float w);
        Quaternion(float yaw, float pitch, float roll);
        Quaternion(Vector3 v1, Vector3 v2, Vector3 v3);
        Quaternion(Vector3 axis, float angle);

        static Quaternion fromEuler(const Vector3& eulerDegrees);
        static Quaternion fromEuler(float yaw, float pitch, float roll);
        static Quaternion lookAt(const Vector3& direction, const Vector3& up = {0, 0, 1});
        static Quaternion vectorRotation(const Vector3& from, const Vector3& to);
        static Quaternion identity();
        static Quaternion rotationDifference(const Quaternion& from, const Quaternion& to);
        static Quaternion lookAt2(const Vector3& from, const Vector3& to, const Vector3& up = {0, 0, 1});

        [[nodiscard]] float yaw() const;
        [[nodiscard]] float pitch() const;
        [[nodiscard]] float roll() const;
        [[nodiscard]] Vector3 xyz() const;
        [[nodiscard]] Vector3 yawPitchRoll() const;

        [[nodiscard]] Vector3 xAxis() const;
        [[nodiscard]] Vector3 yAxis() const;
        [[nodiscard]] Vector3 zAxis() const;

        // Операции
        [[nodiscard]] Quaternion inverse() const;
        [[nodiscard]] Quaternion normalized() const;
        [[nodiscard]] float length() const;
        [[nodiscard]] float lengthSq() const;
        [[nodiscard]] float dot(const Quaternion& other) const;
        [[nodiscard]] Quaternion slerp(const Quaternion& other, float t) const;
        [[nodiscard]] Quaternion difference(const Quaternion& other) const;

        // Вращение вектора
        [[nodiscard]] Vector3 rotate(const Vector3& v) const;

        // Операторы
        Quaternion operator+(const Quaternion& rhs) const;
        Quaternion operator-(const Quaternion& rhs) const;
        Quaternion operator*(const Quaternion& rhs) const;
        Vector3 operator*(const Vector3& v) const;
        Quaternion operator*(float scalar) const;
        Quaternion operator-() const;
        bool operator==(const Quaternion& rhs) const;

        [[nodiscard]] std::string toString() const;
    };
}

#endif