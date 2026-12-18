#include "animation/AnimationExpression.hpp"

namespace animation {
    namespace {
        uint32_t g_animLcgState = 0x2545F491u;
        AnimExpression::CompileFn g_expressionCompiler = nullptr;
    }

    uint32_t& animLcgState() {
        return g_animLcgState;
    }

    uint32_t animLcgNext() {
        uint32_t& x = animLcgState();
        x = x * 1664525u + 1013904223u;
        return x;
    }

    void AnimExpression::setCompiler(CompileFn compiler) {
        g_expressionCompiler = compiler;
    }

    AnimExpression AnimExpression::compile(std::string_view text,
                                           const std::unordered_set<uint64_t>* declared) {
        if (!g_expressionCompiler) return fromCompiled({}, 0.f, true, false);
        return g_expressionCompiler(text, declared);
    }
} // namespace animation
