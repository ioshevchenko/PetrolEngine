#pragma once

#include <cstdint>
#include <vector>

// Pure state predicates shared by GameObject/UnitManager/Scene and header-only tests. Mirrors the
// unit registration contract: category/membership and the script active flag do NOT decide whether
// a unit is ticked/rendered; enabled gates tick membership, and rendering follows the unit's own
// enabled && visible (plus permanent-render-disable), with linked descendants hidden while an
// ancestor is disabled/invisible without mutating the child's own flags.
namespace world::unit_state {

// Category membership test: an object stores one category INDEX; queries pass a category MASK with
// one bit per index. Membership is therefore "is my index's bit set in the mask".
inline bool categoryMatches(int32_t category, uint64_t mask) {
    return category >= 0 && category < 64 && (mask & (1ull << category)) != 0;
}

inline bool effectiveOwnVisible(bool enabled, bool visible) {
    return enabled && visible;
}

inline bool effectiveRenderVisible(bool enabled, bool visible, bool permanentlyDisabled,
                                   bool ancestorsVisible) {
    return !permanentlyDisabled && ancestorsVisible && effectiveOwnVisible(enabled, visible);
}

// Body/unit enabled bits: bit 0 = body enabled, bit 1 = unit enabled; actor exists iff both.
inline bool bodyActive(bool unitEnabled, bool bodyEnabled) {
    return unitEnabled && bodyEnabled;
}

// Active-update registration has no category or active-flag term.
inline bool shouldTick(bool exists, bool dead, bool enabled) {
    return exists && !dead && enabled;
}

// Category-limit policy: eviction triggers when bucket count is strictly greater than the limit.
inline bool categoryLimitExceeded(int count, int limit) {
    return count > limit;
}

// Dual-limited policy: target bucket count + partner bucket count > limit.
inline bool categoryDualLimitExceeded(int count, int partnerCount, int limit) {
    return count + partnerCount > limit;
}

// Timed policy: elapsed since bucket-membership timestamp >= seconds (float).
inline bool categoryTimedExpired(float nowSeconds, float insertedAtSeconds, float seconds) {
    return (nowSeconds - insertedAtSeconds) >= seconds;
}

// Category bucket list: enabled units insert at head (front), disabled units at tail (back);
// policy evicts the tail while count > limit.
template <class T>
inline void categoryBucketInsert(std::vector<T>& units, T unit, bool enabled) {
    if (enabled) units.insert(units.begin(), unit);
    else         units.push_back(unit);
}

template <class T>
inline T categoryBucketEvictTail(std::vector<T>& units) {
    T victim = units.back();
    units.pop_back();
    return victim;
}

} // namespace world::unit_state
