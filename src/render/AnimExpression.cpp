// The neutral compiled-program evaluator is defined inline in
// animation/AnimationExpression.hpp so both the base runtime and external format modules can link
// without a separate implementation object. This translation unit remains as the base-library
// anchor for the expression interface (and is compiled by the lightweight test target).
#include "AnimExpression.hpp"
