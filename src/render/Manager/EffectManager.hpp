#ifndef PETROLENGINE_EFFECTMANAGER_HPP
#define PETROLENGINE_EFFECTMANAGER_HPP

namespace core::math {
    struct Quaternion;
    struct Vector3;
}

namespace render::manager {
    class EffectManager {
    public:
        // Управление системой
        void setUpdateEnabled(bool enabled) {}
        void setRenderingEnabled(bool enabled) {}
        void setSpawnsEnabled(bool enabled) {}
        void setQuality(int quality) {}

        // Спавн/убийство эффектов
        int spawn(/* EffectParams */) { return -1; }
        void kill(int id) {}
        void fadeKill(int id) {}
        bool alive(int id) { return false; }

        // Трансформации
        void move(int id, const core::math::Vector3& pos) {}
        void rotate(int id, const core::math::Quaternion& rot) {}
        void moveRotate(int id, const core::math::Vector3& pos,
                        const core::math::Quaternion& rot) {}

        // Заморозка/скрытие
        void setFrozen(int id, bool frozen) {}
        void setAllFrozen(bool frozen) {}
        void setHidden(int id, bool hidden) {}
        void setAllHidden(bool hidden) {}
        void setRemainingLifetime(int id, float time) {}
        void pushFreezeScope() {}
        void popFreezeScope() {}

        // Таймер
        void setTimer(int id, float time) {}
        float getTimer(int id) { return 0.0f; }

        // Simulator переменные
        void setSimulatorVarInt(int id, int var, int value) {}
        void setSimulatorVarFloat(int id, int var, float value) {}
        void setSimulatorVarAllInt(int var, int value) {}
        void setSimulatorVarAllFloat(int var, float value) {}

        // Listener/Camera
        void registerListener(/* ... */) {}
        void addCamera(/* ... */) {}

        // Обновление (вызывается движком)
        void update(float dt) {}
    };
}

#endif
