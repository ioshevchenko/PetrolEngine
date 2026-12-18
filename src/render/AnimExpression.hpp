#pragma once
// Compatibility wrapper over the neutral animation expression program/evaluator. External
// modules can register their own expression compiler through the format seam.
#include "animation/AnimationExpression.hpp"

namespace render {

using AnimExpression = animation::AnimExpression;
using animation::animLcgNext;
using animation::animLcgState;

} // namespace render
