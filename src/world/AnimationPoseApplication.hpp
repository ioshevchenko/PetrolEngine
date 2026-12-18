#ifndef PETROLENGINE_ANIMATIONPOSEAPPLICATION_HPP
#define PETROLENGINE_ANIMATIONPOSEAPPLICATION_HPP

#include <cstdint>

namespace world {

inline bool shouldApplySkeletonPose(uint64_t nodeHash, uint64_t explicitRootHash) {
    return nodeHash != 0 && nodeHash != explicitRootHash;
}

inline bool shouldApplyClipRotation(uint64_t nodeHash, bool ikImplemented) {
    constexpr uint64_t kHeadHash = 0x7e243c9bffda2d2aULL;
    return !ikImplemented || nodeHash != kHeadHash;
}

} // namespace world

#endif
