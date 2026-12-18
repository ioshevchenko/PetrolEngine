// Сфера отсечения юнита строится вокруг реальной геометрии, а не вокруг корня юнита.
//
// Баг, который эти тесты закрывают: оружие в руках пропадало целиком при определённом угле
// камеры. Трёхобъектный Unit:link переподвешивает ветку нод ребёнка в дерево родителя, и корень
// дочернего юнита после этого не обновляется (Scene::update, ветка hasLinkedObjectBranch).
// Рисуется оружие по мировому трансформу ноды — у рук, а отсекалось по сфере вокруг корня —
// в точке спавна. Как только точка спавна уходила из фрустума, оружие исчезало.
#include "test_main.hpp"
#include "world/CullSphere.hpp"

#include <cmath>

using core::math::Quaternion;
using core::math::Vector3;
using world::CullMeshBounds;
using world::cullSphereFromMeshes;

namespace {
    bool near(const float a, const float b, const float eps = 1e-2f) {
        return std::fabs(a - b) <= eps;
    }

    // Меш «оружия»: коробка вокруг своей ноды.
    CullMeshBounds weaponMesh(const Vector3& worldPos, const Quaternion& worldRot = Quaternion()) {
        CullMeshBounds m;
        m.worldPosition = worldPos;
        m.worldRotation = worldRot;
        m.boundsMin = {-10.f, -40.f, -8.f};
        m.boundsMax = {10.f, 40.f, 8.f};
        return m;
    }

    // Плоскость фрустума: точка внутри, если a*x+b*y+c*z+d >= -radius.
    struct Plane { float a, b, c, d; };
    bool sphereOutside(const Plane& pl, const Vector3& c, const float r) {
        return pl.a * c.x + pl.b * c.y + pl.c * c.z + pl.d < -r;
    }
}

TEST_CASE(cullsphere_empty_unit_has_no_radius) {
    // Логический юнит без геометрии не отсекается вовсе — radius 0 это сигнал вызывающей стороне.
    CHECK(near(cullSphereFromMeshes({}).radius, 0.f));
}

TEST_CASE(cullsphere_wraps_the_geometry_it_is_given) {
    const auto s = cullSphereFromMeshes({weaponMesh({0.f, 0.f, 0.f})});
    CHECK(near(s.center.x, 0.f));
    CHECK(near(s.center.y, 0.f));
    CHECK(near(s.center.z, 0.f));
    // Радиус равен полудиагонали коробки, а не её самой длинной стороне.
    CHECK(near(s.radius, std::sqrt(10.f * 10.f + 40.f * 40.f + 8.f * 8.f)));
}

TEST_CASE(cullsphere_follows_the_node_not_the_stale_unit_root) {
    // Оружие отрисовывается у рук игрока, а корень юнита остался в точке спавна.
    const Vector3 handsWorld{1200.f, -350.f, 165.f};
    const auto s = cullSphereFromMeshes({weaponMesh(handsWorld)});
    CHECK(near(s.center.x, handsWorld.x));
    CHECK(near(s.center.y, handsWorld.y));
    CHECK(near(s.center.z, handsWorld.z));
    // И радиус не раздувается до расстояния от точки спавна — иначе сфера накрыла бы пол-уровня
    // и отсечение перестало бы работать вообще.
    CHECK(s.radius < 60.f);
}

TEST_CASE(cullsphere_keeps_a_weapon_that_the_stale_root_would_have_culled) {
    // Ровно репродукция симптома. Плоскость — левая граница кадра: всё с x < 1000 за кадром.
    const Plane leftEdge{1.f, 0.f, 0.f, -1000.f};
    const Vector3 staleSpawnRoot{0.f, 0.f, 0.f}; // юнит заспавнили у начала координат
    const Vector3 handsWorld{1200.f, -350.f, 165.f};

    const auto s = cullSphereFromMeshes({weaponMesh(handsWorld)});

    // Старое поведение: сфера вокруг корня — оружие выкидывается, хотя оно на экране.
    CHECK(sphereOutside(leftEdge, staleSpawnRoot, s.radius));
    // Новое: сфера вокруг реальной геометрии — оружие остаётся.
    CHECK(!sphereOutside(leftEdge, s.center, s.radius));
}

TEST_CASE(cullsphere_accounts_for_node_rotation) {
    // Повёрнутая нода разворачивает коробку; центр остаётся на месте, радиус не уменьшается.
    const Quaternion yaw90(Vector3(0.f, 0.f, 1.f), 3.14159265f * 0.5f); // конструктор берёт РАДИАНЫ
    const auto upright = cullSphereFromMeshes({weaponMesh({0.f, 0.f, 0.f})});
    const auto turned  = cullSphereFromMeshes({weaponMesh({0.f, 0.f, 0.f}, yaw90)});
    CHECK(near(turned.center.x, 0.f));
    CHECK(near(turned.center.y, 0.f));
    CHECK(near(turned.radius, upright.radius));
}

TEST_CASE(cullsphere_spans_several_meshes) {
    // Несколько мешей на разных нодах — сфера накрывает их все.
    const auto s = cullSphereFromMeshes({weaponMesh({-100.f, 0.f, 0.f}),
                                         weaponMesh({100.f, 0.f, 0.f})});
    CHECK(near(s.center.x, 0.f));
    CHECK(s.radius >= 110.f);
}
