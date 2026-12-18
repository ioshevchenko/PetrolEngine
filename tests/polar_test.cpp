// Polar — сферическая координата (радиус + pitch/spin в градусах, Z вверх).
//
// Пара to_vector/to_polar критична для камеры: камера гоняет направление взгляда
// через неё по кругу (to_polar -> Polar(1, pitch, spin) -> to_vector -> mrotation.set_look_at),
// и никакой Rotation в этой цепочке не участвует. Перепутанный atan2 не уронит ничего — он просто
// зеркалит взгляд игрока, а такое ловится только глазами. Поэтому инварианты проверяются здесь.
#include "test_main.hpp"
#include "core/Math/Polar.hpp"
#include "core/Math/Vector3.hpp"

#include <cmath>

using core::math::Polar;
using core::math::Vector3;

namespace {
    bool near(const float a, const float b, const float eps = 1e-3f) {
        return std::fabs(a - b) <= eps;
    }

    bool nearVec(const Vector3 &v, const float x, const float y, const float z) {
        return near(v.x, x) && near(v.y, y) && near(v.z, z);
    }
}

TEST_CASE(polar_axis_convention_matches_the_original) {
    // Азимут отсчитывается от +X к +Y, подъём — к +Z:
    // x = r*cos(pitch)*cos(spin), y = r*cos(pitch)*sin(spin), z = r*sin(pitch).
    CHECK(nearVec(Polar(1.f, 0.f, 0.f).toVector(), 1.f, 0.f, 0.f));
    CHECK(nearVec(Polar(1.f, 0.f, 90.f).toVector(), 0.f, 1.f, 0.f));
    CHECK(nearVec(Polar(1.f, 0.f, 180.f).toVector(), -1.f, 0.f, 0.f));
    CHECK(nearVec(Polar(1.f, 90.f, 0.f).toVector(), 0.f, 0.f, 1.f));
    CHECK(nearVec(Polar(1.f, -90.f, 0.f).toVector(), 0.f, 0.f, -1.f));
    // Радиус масштабирует, а не нормализуется.
    CHECK(nearVec(Polar(5.f, 0.f, 0.f).toVector(), 5.f, 0.f, 0.f));
}

TEST_CASE(polar_and_vector_are_exact_inverses) {
    // Именно этот round-trip делает камера каждый кадр.
    for (const float pitch: {-80.f, -45.f, -10.f, 0.f, 10.f, 45.f, 80.f}) {
        for (const float spin: {-179.f, -90.f, -30.f, 0.f, 30.f, 90.f, 179.f}) {
            const Polar in(1.f, pitch, spin);
            const Polar out = Polar::fromVector(in.toVector());
            CHECK(near(out.r, 1.f));
            CHECK(near(out.pitch, pitch, 1e-2f));
            CHECK(near(out.spin, spin, 1e-2f));
        }
    }
}

TEST_CASE(polar_from_zero_vector_is_zero_not_nan) {
    // Нулевой вектор приходит из вполне обычных мест — например, разность двух совпавших позиций.
    // Деление на длину дало бы NaN, и он бы дальше молча растёкся по повороту камеры.
    const Polar p = Polar::fromVector(Vector3(0.f, 0.f, 0.f));
    CHECK(p.r == 0.f);
    CHECK(!std::isnan(p.pitch));
    CHECK(!std::isnan(p.spin));
    CHECK(p.pitch == 0.f);
    CHECK(p.spin == 0.f);
}

TEST_CASE(polar_with_reference_measures_angles_in_the_given_frame) {
    const Vector3 up(0.f, 0.f, 1.f);
    const Vector3 fwd(1.f, 0.f, 0.f);

    // Направление совпадает с опорным — значит смещения нет ни по одной оси.
    const Polar same = Polar::fromVectorWithReference(fwd, fwd, up);
    CHECK(near(same.r, 1.f));
    CHECK(near(same.pitch, 0.f));
    CHECK(near(same.spin, 0.f));

    // Поворот на 90° вправо от опорного: spin = atan2(sr, sf), правая ось R = U' x F.
    const Polar right = Polar::fromVectorWithReference(Vector3(0.f, -1.f, 0.f), fwd, up);
    CHECK(near(right.r, 1.f));
    CHECK(near(right.pitch, 0.f));
    CHECK(near(std::fabs(right.spin), 90.f));

    // Прямо вверх — весь угол уходит в pitch, независимо от опорного направления.
    const Polar above = Polar::fromVectorWithReference(up, fwd, up);
    CHECK(near(above.pitch, 90.f));
}

TEST_CASE(polar_with_reference_survives_a_degenerate_frame) {
    // up, параллельный reference, оставляет U' нулевым: базис построить не из чего. Результат
    // может быть каким угодно осмысленным, но не NaN — HUDHitDirection крутит по нему индикатор.
    const Vector3 fwd(0.f, 0.f, 1.f);
    const Polar p = Polar::fromVectorWithReference(Vector3(1.f, 0.f, 0.f), fwd, fwd);
    CHECK(!std::isnan(p.r));
    CHECK(!std::isnan(p.pitch));
    CHECK(!std::isnan(p.spin));
}
