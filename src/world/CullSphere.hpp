#pragma once

// Сфера отсечения юнита — вокруг того, ГДЕ ГЕОМЕТРИЯ РЕАЛЬНО РИСУЕТСЯ.
//
// Меш рисуется по мировому трансформу своей ноды (world::resolveModelTransform ->
// mi.node->getPosition()), а не по трансформу юнита. Обычно это одно и то же место, и
// отсечение сферой вокруг начала юнита с кешированным радиусом корректно и дёшево.
//
// Но Unit:link(parent_bone, child, child_object) — трёхобъектный линк — ПЕРЕПОДВЕШИВАЕТ ветку
// нод ребёнка в дерево родителя (GameObject::alignLinkedObjectBranch), и корень дочернего юнита после
// этого намеренно не обновляется (Scene::update: "Three-object links ... need no synthetic
// per-frame unit-root update"). Геометрия при этом едет за костью родителя, а GameObject::getPosition()
// навсегда остаётся там, где юнит заспавнили. Именно так линкуется КАЖДОЕ оружие в руках —
// PlayerInventory:_link_weapon делает parent_unit:link(obj3d_name, unit, orientation_object) —
// а также маски и навесное. Сфера отсечения оказывалась в точке спавна, и оружие пропадало
// целиком, как только эта точка уходила из фрустума: чистая функция угла камеры.
//
// Поэтому для таких юнитов центр и радиус считаются по мировым трансформам нод мешей — тем
// самым, которыми меш и рисуется.
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

#include <cmath>
#include <vector>

namespace world {

// Один меш в том виде, в каком его увидит отрисовка.
struct CullMeshBounds {
    core::math::Vector3 worldPosition;    // resolveModelTransform(...).position
    core::math::Quaternion worldRotation; // resolveModelTransform(...).rotation
    core::math::Vector3 localScale{1.f, 1.f, 1.f};
    core::math::Vector3 boundsMin{0.f, 0.f, 0.f};
    core::math::Vector3 boundsMax{0.f, 0.f, 0.f};
};

struct CullSphere {
    core::math::Vector3 center{0.f, 0.f, 0.f};
    float radius = 0.f; // 0 — геометрии нет, отсекать нечего
};

// Мировой AABB всех мешей, свёрнутый в сферу вокруг его центра. Пустой список даёт radius 0,
// что вызывающая сторона трактует как «юнит без геометрии» и не отсекает.
inline CullSphere cullSphereFromMeshes(const std::vector<CullMeshBounds>& meshes) {
    bool any = false;
    core::math::Vector3 mn{0.f, 0.f, 0.f}, mx{0.f, 0.f, 0.f};

    for (const auto& m : meshes) {
        for (int ci = 0; ci < 8; ++ci) {
            const core::math::Vector3 corner((ci & 1) ? m.boundsMax.x : m.boundsMin.x,
                                             (ci & 2) ? m.boundsMax.y : m.boundsMin.y,
                                             (ci & 4) ? m.boundsMax.z : m.boundsMin.z);
            const core::math::Vector3 scaled(corner.x * m.localScale.x,
                                             corner.y * m.localScale.y,
                                             corner.z * m.localScale.z);
            const core::math::Vector3 w = m.worldRotation.rotate(scaled) + m.worldPosition;
            if (!any) { mn = w; mx = w; any = true; continue; }
            mn.x = std::fmin(mn.x, w.x); mx.x = std::fmax(mx.x, w.x);
            mn.y = std::fmin(mn.y, w.y); mx.y = std::fmax(mx.y, w.y);
            mn.z = std::fmin(mn.z, w.z); mx.z = std::fmax(mx.z, w.z);
        }
    }
    if (!any) return {};

    CullSphere s;
    s.center = (mn + mx) * 0.5f;
    const core::math::Vector3 half = mx - s.center;
    s.radius = std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z);
    return s;
}

} // namespace world
