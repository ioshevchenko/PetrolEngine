#include "UnitManager.h"
#include "world/ObjectMembership.hpp"
#include "world/UnitStateRules.hpp"

#include <algorithm>

namespace core::manager {
    const std::vector<std::shared_ptr<GameObject> > &UnitManager::getUnits() {
        return m_units;
    }

    void UnitManager::addUnit(const std::shared_ptr<GameObject> &unit) {
        if (!unit) return;
        m_units.push_back(unit);
        refreshActive(unit.get());
        // Runtime membership providers mirror the new unit's initial category/membership.
        world::objectMembership().notifyUnitAdded(unit.get());
    }

    void UnitManager::removeUnit(GameObject *rawUnit) {
        if (!rawUnit) return;
        std::erase(m_activeUnits, rawUnit);
        world::objectMembership().notifyUnitRemoved(rawUnit);
        const auto it = std::ranges::find_if(m_units,
                                             [rawUnit](const std::shared_ptr<GameObject> &u) {
                                                 return u.get() == rawUnit;
                                             });
        if (it != m_units.end()) m_units.erase(it);
    }

    void UnitManager::refreshActive(GameObject* unit) {
        if (!unit) return;
        const bool exists = std::ranges::any_of(m_units, [unit](const std::shared_ptr<GameObject>& u) {
            return u.get() == unit;
        });
        // Active update registration is gated by enabled/live state, not by membership category
        // or the active flag.
        const bool shouldBeActive =
            world::unit_state::shouldTick(exists, unit->isDead(), unit->isEnabled());
        const auto it = std::ranges::find(m_activeUnits, unit);
        if (shouldBeActive) {
            if (it == m_activeUnits.end()) m_activeUnits.push_back(unit);
        } else if (it != m_activeUnits.end()) {
            m_activeUnits.erase(it);
        }
        world::objectMembership().notifyUnitStateChanged(unit);
    }

    void UnitManager::clear() {
        m_units.clear();
        m_activeUnits.clear();
        world::objectMembership().notifyUnitsCleared();
    }
}
