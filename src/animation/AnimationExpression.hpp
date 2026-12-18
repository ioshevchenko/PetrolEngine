#ifndef PETROLENGINE_ANIMATION_EXPRESSION_HPP
#define PETROLENGINE_ANIMATION_EXPRESSION_HPP

// Neutral animation expression program + evaluator. The expression language is compiled by an
// external parser registered through AnimExpression::setCompiler; this header only stores the
// compiled program (RPN of vec3 operations) and evaluates it. The result is the .x of the top of
// the stack. Used for <anim weight>, state `speed`, <to weight> and TimeBlend weights.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace animation {

// Process-global animation LCG shared by weighted picks and rnd(). Storage and
// the compiler hook live in PetrolEngine.Core.dll so every module sees the same state.
uint32_t& animLcgState();
uint32_t animLcgNext();

namespace expr {

enum Op : uint8_t {
    OpSemi, OpComma, OpOr, OpAnd, OpEq, OpNe, OpLt, OpLe, OpGt, OpGe, OpAdd, OpSub, OpMul, OpDiv,
    OpNeg, OpPlus, OpNot,
    FnSin, FnCos, FnAbs, FnTest, FnClamp, FnRange, FnRnd, FnVector, FnX, FnY, FnZ, FnLength,
    FnNormal, FnDot, FnCross,
};

struct V3 { float x, y, z; };
inline V3 splat(float f) { return {f, f, f}; }

inline float rangeFn(float x, float lo, float hi, float fade) {
    if (fade == 0.f) return (lo <= x && x <= hi) ? 1.f : 0.f;
    if (x < lo) return std::max(0.f, 1.f - (lo - x) / fade);
    if (x < hi) return 1.f;
    return std::max(0.f, 1.f - (x - hi) / fade);
}

} // namespace expr

class AnimExpression {
public:
    using CompileFn = AnimExpression (*)(std::string_view,
                                         const std::unordered_set<uint64_t>*);

    // `declared` (optional) is the set of Idstring hashes of the machine's declared <global>/<param>
    // names. With it, an identifier that is neither declared, a built-in nor a function/operator word
    // is dropped from the token stream by the registered compiler. Without it every unrecognised
    // identifier is a live variable that reads 0 when absent from the param map at eval time.
    static void setCompiler(CompileFn compiler);
    [[nodiscard]] static AnimExpression compile(
        std::string_view text, const std::unordered_set<uint64_t>* declared = nullptr);

    // params: name-hash -> value (scalar, splatted). `speed` is the built-in variable (default 1).
    // A malformed program (stack underflow, compiler UB) evaluates to 0.
    // `defaults` (optional) are the registered default values of the declared names: the variable
    // table is seeded with the attribute default when a name is registered; a name absent from
    // `params` reads its default, and 0 only when it has none either.
    [[nodiscard]] float eval(const std::unordered_map<uint64_t, float>& params, float speed = 1.f,
                             const std::unordered_map<uint64_t, float>* defaults = nullptr) const {
        if (m_folded) return m_constResult;
        using namespace expr;
        V3 st[65];
        int sp = 0;
        for (const Item& it : m_items) {
            switch (it.kind) {
                case Item::Const: st[sp++] = {it.v[0], it.v[1], it.v[2]}; continue;
                case Item::VarSpeed: st[sp++] = splat(speed); continue;
                case Item::VarParam: {
                    // Absent from the live map -> the registered default, else 0.
                    const auto f = params.find(it.hash);
                    float v = 0.f;
                    if (f != params.end()) v = f->second;
                    else if (defaults) {
                        const auto d = defaults->find(it.hash);
                        if (d != defaults->end()) v = d->second;
                    }
                    st[sp++] = splat(v);
                    continue;
                }
                case Item::Op: break;
            }
            switch (it.op) {
                case OpSemi: sp = 0; break;
                case OpComma: break;
                case OpOr: {
                    const float r = (st[sp - 2].x != 0.f || st[sp - 1].x != 0.f) ? 1.f : 0.f;
                    sp -= 2; st[sp++] = splat(r); break;
                }
                case OpAnd: {
                    const float r = (st[sp - 2].x != 0.f && st[sp - 1].x != 0.f) ? 1.f : 0.f;
                    sp -= 2; st[sp++] = splat(r); break;
                }
                case OpEq: case OpNe: case OpLt: case OpLe: case OpGt: case OpGe: {
                    const float a = st[sp - 2].x, b = st[sp - 1].x;
                    bool r = false;
                    switch (it.op) {
                        case OpEq: r = a == b; break;
                        case OpNe: r = a != b; break;
                        // Coded as negations, so a NaN operand gives 1 for all four.
                        case OpLt: r = !(b <= a); break;
                        case OpLe: r = !(a > b); break;
                        case OpGt: r = !(a <= b); break;
                        default:   r = !(a < b); break;
                    }
                    sp -= 2; st[sp++] = splat(r ? 1.f : 0.f); break;
                }
                case OpAdd: case OpSub: case OpMul: case OpDiv: {
                    const V3 a = st[sp - 2], b = st[sp - 1];
                    V3 r;
                    switch (it.op) {
                        case OpAdd: r = {a.x + b.x, a.y + b.y, a.z + b.z}; break;
                        case OpSub: r = {a.x - b.x, a.y - b.y, a.z - b.z}; break;
                        case OpMul: r = {a.x * b.x, a.y * b.y, a.z * b.z}; break;
                        default:    // a component with a divisor of exactly 0 gives 0
                            r = {b.x == 0.f ? 0.f : a.x / b.x, b.y == 0.f ? 0.f : a.y / b.y,
                                 b.z == 0.f ? 0.f : a.z / b.z}; break;
                    }
                    sp -= 2; st[sp++] = r; break;
                }
                case OpNeg: st[sp - 1] = {-st[sp - 1].x, -st[sp - 1].y, -st[sp - 1].z}; break;
                case OpPlus: break;
                case OpNot: st[sp - 1] = splat(st[sp - 1].x == 0.f ? 1.f : 0.f); break;
                case FnSin: st[sp - 1] = splat(std::sin(st[sp - 1].x)); break;
                case FnCos: st[sp - 1] = splat(std::cos(st[sp - 1].x)); break;
                case FnAbs: st[sp - 1] = splat(std::fabs(st[sp - 1].x)); break;
                case FnTest: {
                    const V3 r = st[sp - 3].x != 0.f ? st[sp - 2] : st[sp - 1];
                    sp -= 3; st[sp++] = r; break;
                }
                case FnClamp: {   // only the upper bound is applied: clamp(-5,0,1) = -5
                    const V3 a = st[sp - 3];
                    const V3 r = a.x < st[sp - 1].x ? a : splat(std::max(st[sp - 2].x, st[sp - 1].x));
                    sp -= 3; st[sp++] = r; break;
                }
                case FnRange: {
                    const float r = rangeFn(st[sp - 4].x, st[sp - 3].x, st[sp - 2].x, st[sp - 1].x);
                    sp -= 4; st[sp++] = splat(r); break;
                }
                case FnRnd: st[sp++] = splat(static_cast<float>(animLcgNext()) * 2.3283064e-10f); break;
                case FnVector: {
                    const V3 r{st[sp - 3].x, st[sp - 2].x, st[sp - 1].x};
                    sp -= 3; st[sp++] = r; break;
                }
                case FnX: st[sp - 1] = splat(st[sp - 1].x); break;
                case FnY: st[sp - 1] = splat(st[sp - 1].y); break;
                case FnZ: st[sp - 1] = splat(st[sp - 1].z); break;
                case FnLength: {
                    const V3 v = st[sp - 1];
                    st[sp - 1] = splat(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z)); break;
                }
                case FnNormal: {
                    const V3 v = st[sp - 1];
                    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                    st[sp - 1] = l < 1e-4f ? splat(0.f) : V3{v.x / l, v.y / l, v.z / l};
                    break;
                }
                case FnDot: {
                    const V3 a = st[sp - 2], b = st[sp - 1];
                    sp -= 2; st[sp++] = splat(a.x * b.x + a.y * b.y + a.z * b.z); break;
                }
                case FnCross: {
                    const V3 a = st[sp - 2], b = st[sp - 1];
                    sp -= 2;
                    st[sp++] = {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
                    break;
                }
            }
        }
        return sp > 0 ? st[sp - 1].x : 0.f;
    }

    [[nodiscard]] bool isConstant() const { return m_folded; }
    [[nodiscard]] bool valid() const { return m_valid; }

    struct Item {
        enum Kind : uint8_t { Op, VarParam, VarSpeed, Const } kind;
        uint8_t op = 0;
        uint64_t hash = 0;       // VarParam
        float v[3] = {0, 0, 0};  // Const
    };

    static AnimExpression fromCompiled(std::vector<Item> items, float constResult,
                                       bool folded, bool valid) {
        AnimExpression out;
        out.m_items = std::move(items);
        out.m_constResult = constResult;
        out.m_folded = folded;
        out.m_valid = valid;
        return out;
    }

private:
    std::vector<Item> m_items;
    float m_constResult = 0.f;
    bool m_folded = false;
    bool m_valid = true;
};

} // namespace animation

#endif
