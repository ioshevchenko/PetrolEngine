// world_to_screen — проекция для HUD-индикаторов.
//
// Баг, который эти тесты закрывают: индикатор цели, когда игрок отворачивается от задания,
// залипал в одном положении. Причина — биндинг возвращал (0,0,0) для всего, что позади
// near-плоскости, а HUDManager:_update_waypoints строит направление стрелки как
// (world_to_screen(pos) - центр панели): постоянный ноль на входе = постоянное направление.
// Проекция делит на МОДУЛЬ глубины и ничего не обрезает.
#include "test_main.hpp"
#include "render/ScreenProjection.hpp"

#include <cmath>

using core::math::Vector3;
using render::CameraProjection;
using render::projectToNdc;

namespace {
    bool near(const float a, const float b, const float eps = 1e-3f) {
        return std::fabs(a - b) <= eps;
    }

    // Камера в начале координат, смотрит вдоль +Y, Z вверх. fov 90 по горизонтали, aspect 1.
    CameraProjection makeCamera(const float yawDeg = 0.f) {
        const float yaw = yawDeg * 3.14159265358979f / 180.f;
        CameraProjection cam;
        cam.position = {0.f, 0.f, 0.f};
        cam.forward = {-std::sin(yaw), std::cos(yaw), 0.f};
        cam.right = {std::cos(yaw), std::sin(yaw), 0.f};
        cam.up = {0.f, 0.f, 1.f};
        cam.projX = 1.f; // cot(45)
        cam.projY = 1.f;
        return cam;
    }
}

TEST_CASE(project_point_in_front_lands_where_expected) {
    const auto cam = makeCamera();
    // Точка на 100 вперёд и 100 вправо — ровно правый край при fov 90.
    const auto p = projectToNdc(cam, {100.f, 100.f, 0.f});
    CHECK(near(p.x, 1.f));
    CHECK(near(p.y, 0.f));
    CHECK(near(p.z, 100.f));
    // Вверх — положительный Y в NDC.
    CHECK(projectToNdc(cam, {0.f, 100.f, 50.f}).y > 0.f);
}

TEST_CASE(project_behind_camera_keeps_the_side_the_target_is_really_on) {
    const auto cam = makeCamera();
    // Цель позади и СЛЕВА (right = +X, значит слева = -X).
    const auto left = projectToNdc(cam, {-50.f, -100.f, 0.f});
    CHECK(left.x < 0.f);  // осталась слева, не зеркалится через центр
    CHECK(left.z < 0.f);  // глубина знаковая: позади камеры она отрицательная
    // И справа — тоже со своей стороны.
    const auto right = projectToNdc(cam, {50.f, -100.f, 0.f});
    CHECK(right.x > 0.f);
}

TEST_CASE(project_behind_camera_is_never_the_origin) {
    // Именно это ломало индикатор: любая точка позади давала (0,0,0), направление стрелки
    // вырождалось в константу и она застывала в одном углу.
    const auto cam = makeCamera();
    for (const float x: {-300.f, -50.f, 50.f, 300.f}) {
        const auto p = projectToNdc(cam, {x, -200.f, 0.f});
        CHECK(!(near(p.x, 0.f) && near(p.y, 0.f)));
    }
}

TEST_CASE(project_follows_the_camera_as_it_turns_away) {
    // Цель стоит на месте, игрок отворачивается. Экранный X обязан ехать вместе с поворотом,
    // а не прыгать в одно фиксированное значение.
    const Vector3 target{0.f, 500.f, 0.f};
    float prev = projectToNdc(makeCamera(0.f), target).x;
    for (const float yaw: {20.f, 40.f, 60.f, 80.f}) {
        const float cur = projectToNdc(makeCamera(yaw), target).x;
        CHECK(cur > prev); // поворачиваемся влево — цель уезжает вправо по экрану
        prev = cur;
    }
    // За 90 градусов цель оказывается позади. Деление на модуль глубины оставляет её с той же
    // стороны экрана (стрелка не перескакивает через центр) и уводит обратно к краю кадра
    // зеркально по углу: 100 градусов даёт ту же координату, что и 80.
    CHECK(projectToNdc(makeCamera(130.f), target).x > 0.f);
    CHECK(projectToNdc(makeCamera(170.f), target).x > 0.f);
    CHECK(near(projectToNdc(makeCamera(100.f), target).x,
               projectToNdc(makeCamera(80.f), target).x, 1e-2f));
    // Зеркальный поворот в другую сторону — зеркальная координата.
    CHECK(near(projectToNdc(makeCamera(-130.f), target).x,
               -projectToNdc(makeCamera(130.f), target).x, 1e-2f));
}

TEST_CASE(project_point_in_the_camera_plane_is_zeroed) {
    // Единственный особый случай оригинала: глубина ровно 0.
    const auto p = projectToNdc(makeCamera(), {100.f, 0.f, 25.f});
    CHECK(near(p.x, 0.f));
    CHECK(near(p.y, 0.f));
    CHECK(near(p.z, 0.f));
}
