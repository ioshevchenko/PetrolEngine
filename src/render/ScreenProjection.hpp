#pragma once
// Перспективная проекция точки мира в NDC (ветка perspective).
//
// Вынесено из Gui-биндинга отдельной функцией по одной причине: у неё есть поведение,
// которое выглядит как баг, но именно оно и есть правильное. Оригинал делит не на глубину,
// а на её МОДУЛЬ (`fabs`). Точка позади камеры не зеркалится через центр экрана —
// она остаётся с той же стороны, с какой находится на самом деле, просто уезжает далеко за край.
// На этом держится офф-скрин индикатор цели: HUDManager:_update_waypoints считает направление
// стрелки как (world_to_screen(pos) - центр панели) и, если делить на знаковую глубину,
// стрелка при отвороте от цели прыгает в противоположную сторону; если же возвращать нули —
// направление становится константой и стрелка залипает в одном положении.
//
// Единственный особый случай оригинала — глубина ровно 0 (точка в плоскости камеры): x и y
// обнуляются. Near-плоскость проекцию НЕ обрезает.
#include "core/Math/Vector3.hpp"

#include <cmath>

namespace render {
    // Базис камеры + масштабы проекционной матрицы:
    // projX = 1/(width_multiplier * tan(fov/2)), projY = aspect / tan(fov/2).
    // fov ГОРИЗОНТАЛЬНЫЙ: aspect умножает Y, а не делит X.
    struct CameraProjection {
        core::math::Vector3 position{0.f, 0.f, 0.f};
        core::math::Vector3 right{1.f, 0.f, 0.f};   // ось X поворота камеры
        core::math::Vector3 forward{0.f, 1.f, 0.f}; // ось Y — взгляд
        core::math::Vector3 up{0.f, 0.f, 1.f};      // ось Z
        float projX = 1.f;
        float projY = 1.f;
    };

    // Возвращает (ndcX, ndcY, depth): ndc в диапазоне [-1,1] для видимой области, Y вверх,
    // depth — ЗНАКОВАЯ глубина вдоль взгляда (отрицательная = позади камеры). Вызывающая сторона
    // решает, что делать с точками позади: оригинальный HUD отсекает их по dot(forward, dir),
    // а не по тому, что вернула проекция.
    inline core::math::Vector3 projectToNdc(const CameraProjection &cam,
                                            const core::math::Vector3 &world) {
        const float dx = world.x - cam.position.x;
        const float dy = world.y - cam.position.y;
        const float dz = world.z - cam.position.z;

        const float depth = cam.forward.x * dx + cam.forward.y * dy + cam.forward.z * dz;
        if (depth == 0.f) return {0.f, 0.f, 0.f};

        const float vx = cam.right.x * dx + cam.right.y * dy + cam.right.z * dz;
        const float vy = cam.up.x * dx + cam.up.y * dy + cam.up.z * dz;
        const float invDepth = 1.f / std::fabs(depth);
        return {cam.projX * vx * invDepth, cam.projY * vy * invDepth, depth};
    }
}
