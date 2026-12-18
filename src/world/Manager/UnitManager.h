#ifndef PETROLENGINE_UNITMANAGER_H
#define PETROLENGINE_UNITMANAGER_H
#include <memory>
#include <vector>

#include "world/GameObject.hpp"

namespace core::manager {
    class UnitManager {
        std::vector<std::shared_ptr<GameObject>> m_units = {};
        std::vector<GameObject*> m_activeUnits = {};
    public:
        const std::vector<std::shared_ptr<GameObject>> &getUnits();
        const std::vector<GameObject*>& getActiveUnits() const { return m_activeUnits; }
        void addUnit(const std::shared_ptr<GameObject> &unit);
        void removeUnit(GameObject *rawUnit);
        // Re-evaluate active membership after enabled/state changes. Runtime-installed
        // membership providers also receive a state-changed notice via world::objectMembership().
        void refreshActive(GameObject* unit);
        // Drop all units/memberships (runtime membership policies stay installed).
        void clear();
    };
}

#endif
