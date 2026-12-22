#include "AnimationStateMachine.hpp"
#include "FadeRecord.hpp"
#include "AnimExpression.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "animation/AnimationLoader.hpp"
#include "animation/AnimationAssets.hpp"
#include "core/Math/Hash64.hpp"

namespace render {

namespace {
    using core::math::Hash64;

    const uint64_t kBaseSegment = Hash64::hashString("base", 0);

    uint64_t authoredMemberId(uint64_t stateHash, size_t animIndex) {
        const uint64_t id = Hash64::hashString(std::to_string(stateHash) + ":" + std::to_string(animIndex), 0);
        return id ? id : 1; // reserve 0 for an unset identity
    }

    // Resolved masks are scoped by animation definition asset path first. Names are deliberately
    // NOT global: all 47 shipped definitions declare a blend_set called `all`, with different
    // animatable sets/aliases.
    std::unordered_map<uint64_t,
        std::unordered_map<uint64_t, std::shared_ptr<const render::BoneMask>>> s_blendSetsByDef;
    std::unordered_map<uint64_t, std::shared_ptr<AnimationClip>> s_animClips;  // path hash -> clip
    // Definition asset path hash -> its parsed <modifier type="ik"> list (never null past first load).
    std::unordered_map<uint64_t, std::shared_ptr<std::vector<IkModifier>>> s_ikModifiers;
    // Definition asset path hash -> group flags of its (last parsed) <animatable_set>.
    std::unordered_map<uint64_t, std::shared_ptr<const RootGroup>> s_rootGroupsByDef;
    uint32_t s_modifierSerial = 0;   // global <modifier> parse counter
    AnimationStateMachine::ResourceReadFn s_resourceReaderForTest;
    std::shared_ptr<animation::AnimationAssetSource> s_assetSource;
    animation::AnimationClipResolver s_clipResolver;

    std::optional<std::vector<uint8_t>> readAsset(uint64_t pathHash,
                                                  animation::AnimationAssetKind kind) {
        if (s_resourceReaderForTest) return s_resourceReaderForTest(pathHash, kind);
        if (s_assetSource) return s_assetSource->read(pathHash, kind);
        return std::nullopt;
    }

    // Runtime-created states (play_raw) still register/compile through the same variable table.
    struct VarScope {
        std::unordered_set<uint64_t>& declared;
        std::unordered_map<uint64_t, float>& defaults;
        void registerName(uint64_t h, float def) {
            if (declared.insert(h).second) defaults[h] = def;
        }
        [[nodiscard]] std::shared_ptr<const AnimExpression> compile(const std::string& text) const {
            return std::make_shared<const AnimExpression>(AnimExpression::compile(text, &declared));
        }
    };

    // Weighted random index over `exits`. Uses the same LCG the source engine uses for weighted
    // *variant* selection (documented there as state-variant selection, NOT <exit> selection): a
    // process-global uint32_t LCG with the Numerical Recipes constants, mapped to [0,1) by dividing
    // by 2^32. Applying it to <exit> weights is a reasonable transfer, inferred not traced. No
    // shared LCG helper existed in src/render or src/scripting (MathBinding's math.random(table)
    // uses std::mt19937, which src/render must not depend on), so this is the local port. Global
    // state => successive picks vary even across fresh AnimationStateMachine instances.
    // The global animation LCG is x = 1664525x + 1013904223. Shared by <exit> selection and
    // SingleState anim selection. The state lives in AnimExpression.cpp so the expression `rnd()`
    // steps the same generator.
    uint32_t& nativeAnimLcg() { return animLcgState(); }
    uint32_t nativeAnimLcgNext() { return animLcgNext(); }

    // C atof semantics (leading whitespace, longest numeric prefix, 0 when none), locale-free.
    float atofLike(const std::string& s) {
        size_t i = 0;
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        for (size_t end = s.size(); end > i; --end) {
            float v{};
            const auto r = std::from_chars(s.data() + i, s.data() + end, v);
            if (r.ec == std::errc{} && r.ptr == s.data() + end) return v;
        }
        return 0.f;
    }

    uint64_t weightedExitPick(const std::vector<std::pair<uint64_t, float>>& exits) {
        float total = 0.f;
        for (const auto& e : exits) total += e.second > 0.f ? e.second : 0.f;
        if (total <= 0.f) return exits.front().first;
        const uint32_t draw = nativeAnimLcgNext();
        float r = (static_cast<float>(draw) / 4294967296.0f) * total;
        for (const auto& e : exits) {
            const float w = e.second > 0.f ? e.second : 0.f;
            r -= w;
            if (r < 0.f) return e.first;
        }
        return exits.back().first;
    }
} // namespace

bool AnimationStateMachine::registerSubsetBytes(std::span<const uint8_t> bytes) {
    animation::AnimationSubsetAsset asset;
    if (!animation::decodeAnimationSubsetBytes(bytes, asset)) return false;
    for (const auto& entry : asset.entries) {
        m_animNameToPath[entry.nameHash] = entry.pathHash;
        m_animExcludesRootPoint[entry.nameHash] = entry.excludesRootPoint;
        if (entry.hasBlendSetName) m_animBlendSetName[entry.nameHash] = entry.blendSetNameHash;
        else m_animBlendSetName.erase(entry.nameHash);
    }
    return true;
}

bool AnimationStateMachine::loadSubset(uint64_t pathHash) {
    if (!pathHash) return false;
    if (m_subsetsSeen.contains(pathHash)) return true;
    const auto bytes = readAsset(pathHash, animation::AnimationAssetKind::Subset);
    if (!bytes || bytes->empty() || !registerSubsetBytes(*bytes)) return false;
    m_subsetsSeen.insert(pathHash);
    return true;
}

bool AnimationStateMachine::loadDefinitionSubsets() {
    if (!m_definitionAsset || m_definitionSubsetsKnown) return true;
    const auto bytes = readAsset(m_definitionAsset, animation::AnimationAssetKind::Definition);
    if (!bytes || bytes->empty()) return false;
    animation::AnimationDefinitionAsset definition;
    if (!animation::decodeAnimationDefinitionBytes(*bytes, definition)) return false;

    bool matchedSet = false;
    for (const auto& set : definition.animationSets) {
        if (m_animationSetNameHash && set.nameHash != m_animationSetNameHash) continue;
        matchedSet = true;
        for (const uint64_t path : set.subsetPaths) {
            if (std::find(m_subsetPaths.begin(), m_subsetPaths.end(), path) == m_subsetPaths.end())
                m_subsetPaths.push_back(path);
        }
    }
    if (!matchedSet) return false;
    m_definitionSubsetsKnown = true;
    for (const uint64_t path : m_subsetPaths) loadSubset(path);
    return true;
}

void AnimationStateMachine::setAssetSource(std::shared_ptr<animation::AnimationAssetSource> source) {
    s_assetSource = std::move(source);
}

void AnimationStateMachine::setClipResolver(animation::AnimationClipResolver resolver) {
    s_clipResolver = std::move(resolver);
}

void AnimationStateMachine::setResourceReaderForTest(ResourceReadFn reader) {
    s_resourceReaderForTest = std::move(reader);
}

void AnimationStateMachine::clearGlobalCaches() {
    s_blendSetsByDef.clear();
    s_animClips.clear();
    s_ikModifiers.clear();
    s_rootGroupsByDef.clear();
    s_modifierSerial = 0;
    s_resourceReaderForTest = {};
    s_assetSource.reset();
    s_clipResolver = {};
}

void AnimationStateMachine::setBehaviorOptions(const AnimationBehaviorOptions& options) {
    m_behavior = options;
    for (auto& [segmentHash, seg] : m_segments) {
        if (seg.instance) seg.instance->setBehaviorOptions(options);
        for (auto& layer : seg.outgoing)
            if (layer.instance) layer.instance->setBehaviorOptions(options);
    }
}

namespace {
    AnimStateKey::Timebase runtimeTimebase(animation::KeyTimebase tb) {
        switch (tb) {
            case animation::KeyTimebase::Frames: return AnimStateKey::Timebase::Frames;
            case animation::KeyTimebase::Relative: return AnimStateKey::Timebase::Relative;
            case animation::KeyTimebase::Seconds: return AnimStateKey::Timebase::Seconds;
        }
        return AnimStateKey::Timebase::Seconds;
    }
} // namespace

void AnimationStateMachine::applyParsedStates(const animation::ParsedStatesAsset& asset) {
    for (const auto& [nameHash, value] : asset.globals) m_globals.try_emplace(nameHash, value);

    for (const auto& [sh, src] : asset.states) {
        if (m_states.contains(sh)) continue;
        StateDef d;
        d.name = src.name;
        d.loop = src.loop;
        d.animName = src.animName;
        d.exitState = src.exitState;
        d.exits = src.exits;
        d.speed = src.speed;
        d.speedProgram = src.speedProgram;
        d.segment = src.segment;
        d.anims.reserve(src.anims.size());
        for (const auto& a : src.anims) {
            StateDef::StateAnim sa;
            sa.name = a.name;
            sa.weight = a.weight;
            sa.weightExpression = a.weightExpression;
            sa.weightProgram = a.weightProgram;
            sa.excludesRoot = a.excludesRoot;
            sa.fullBodyRoot = a.fullBodyRoot;
            sa.blendSet = a.blendSet;
            sa.fixedTime = a.fixedTime;
            sa.timeProgram = a.timeProgram;
            sa.contributesToLength = a.contributesToLength;
            d.anims.push_back(std::move(sa));
        }
        for (const auto& k : src.keys) {
            AnimStateKey key;
            switch (k.at) {
                case animation::KeyAt::Enter: key.at = AnimStateKey::At::Enter; break;
                case animation::KeyAt::Exit: key.at = AnimStateKey::At::Exit; break;
                case animation::KeyAt::Trigger: key.at = AnimStateKey::At::Trigger; break;
                case animation::KeyAt::Loop: key.at = AnimStateKey::At::Loop; break;
                case animation::KeyAt::FullBlend: key.at = AnimStateKey::At::FullBlend; break;
                case animation::KeyAt::Time: key.at = AnimStateKey::At::Time; break;
            }
            key.timebase = runtimeTimebase(k.timebase);
            key.time = k.time;
            key.callback = k.callback;
            key.className = k.className;
            key.param1 = k.param1;
            key.param2 = k.param2;
            key.param3 = k.param3;
            key.trigger = k.trigger;
            key.extensionKey = k.extKey;
            key.extensionValue = k.extValue;
            d.keys.push_back(std::move(key));
        }
        d.paramDefaults = src.paramDefaults;
        d.blocks = src.blocks;
        d.transitions.reserve(src.transitions.size());
        for (const auto& [redirectHash, alts] : src.transitions) {
            auto& out = d.transitions[redirectHash];
            out.reserve(alts.size());
            for (const auto& alt : alts) {
                StateDef::TransitionAlt a;
                a.target = alt.target;
                a.weightExpr = alt.weightExpr;
                a.weightProgram = alt.weightProgram;
                out.push_back(std::move(a));
            }
        }
        d.blendFrom.exact = src.blendFrom.exact;
        d.blendFrom.groups = src.blendFrom.groups;
        d.isTemplate = src.isTemplate;
        switch (src.kind) {
            case animation::StateKind::Single: d.kind = StateDef::Kind::Single; break;
            case animation::StateKind::Mix: d.kind = StateDef::Kind::Mix; break;
            case animation::StateKind::Empty: d.kind = StateDef::Kind::Empty; break;
            case animation::StateKind::TimeBlend: d.kind = StateDef::Kind::TimeBlend; break;
            case animation::StateKind::Snapshot: d.kind = StateDef::Kind::Snapshot; break;
            case animation::StateKind::Template: d.kind = StateDef::Kind::Template; break;
            case animation::StateKind::Unknown: d.kind = StateDef::Kind::Unknown; break;
        }
        d.defaultBlendOut = src.defaultBlendOut;
        d.defaultBlend = src.defaultBlend;
        d.hasDefaultBlend = src.hasDefaultBlend;
        d.fixedLength = src.fixedLength;
        if (d.kind == StateDef::Kind::TimeBlend)
            d.timeOverride = sharedTimeOverride(m_machineFile, sh);
        m_states[sh] = std::move(d);
        m_stateNames.push_back(sh);
        // Invalidate cached indices on every production/test insert.
        m_stateIndexBuilt = false;
        m_templateChainsBuilt = false;
    }
    for (const auto& [stateHash, animName] : asset.stateToAnimName) {
        if (!m_stateToAnimName.contains(stateHash) && animName)
            m_stateToAnimName[stateHash] = animName;
    }
    for (const auto& [redirectName, targetState] : asset.redirectToState)
        m_redirectToState[redirectName] = targetState;
    for (const auto& [weightName, animName] : asset.paramToAnim)
        m_paramToAnim[weightName] = animName;
}

void AnimationStateMachine::ensureOwnLoaded() {
    if (m_ownLoaded) {
        loadDefinitionSubsets();
        for (const uint64_t path : m_subsetPaths) loadSubset(path);
        syncSharedRawStates();
        return;
    }
    if (!m_machineFile) { m_ownLoaded = true; return; }  // no rig known — bare playPath still works
    if (std::find(m_subsetPaths.begin(), m_subsetPaths.end(), m_machineFile) == m_subsetPaths.end())
        m_subsetPaths.push_back(m_machineFile);
    loadSubset(m_machineFile);
    // Retry if the first use races asset-source installation. Only a successful parse sets m_ownLoaded.
    const auto machineBytes = readAsset(m_machineFile, animation::AnimationAssetKind::StateMachine);
    if (!machineBytes || machineBytes->empty()) return;
    animation::ParsedStatesAsset machineAsset;
    std::unordered_set<uint64_t> existingStates;
    for (const auto& [hash, def] : m_states) existingStates.insert(hash);
    animation::StateParseContext context{&m_declaredNames, &m_registeredDefaults, &existingStates};
    if (!animation::decodeAnimationStatesBytes(*machineBytes, context, nullptr, machineAsset))
        return;
    m_ownLoaded = true;
    if (machineAsset.rootNameHash) m_animationSetNameHash = machineAsset.rootNameHash;
    loadDefinitionSubsets();

    // Pre-seed the segment layering order from the machine's OWN <segment name=.."/> declarations
    // BEFORE any state is entered.
    for (const auto& [segmentHash, parentHash] : machineAsset.segments) {
        segmentFor(segmentHash);
        if (parentHash) m_segmentParent[segmentHash] = parentHash;
    }

    // The machine file's own root can carry <state>/<to>/<anim> directly, plus its closed set of
    // <states file=..> children. Clip aliases are separate in the owning animation definition.
    applyParsedStates(machineAsset);
    for (const uint64_t statesPath : machineAsset.statesFileHashes) {
        if (std::find(m_subsetPaths.begin(), m_subsetPaths.end(), statesPath) == m_subsetPaths.end())
            m_subsetPaths.push_back(statesPath);
        loadSubset(statesPath);
        const auto b = readAsset(statesPath, animation::AnimationAssetKind::States);
        if (!b || b->empty()) continue;
        animation::ParsedStatesAsset statesAsset;
        std::unordered_set<uint64_t> existing;
        for (const auto& [hash, def] : m_states) existing.insert(hash);
        animation::StateParseContext statesContext{&m_declaredNames, &m_registeredDefaults, &existing};
        if (animation::decodeAnimationStatesBytes(*b, statesContext, &machineAsset.timebase, statesAsset))
            applyParsedStates(statesAsset);
    }

    syncSharedRawStates();   // play_raw states other instances of this definition already created

    // <default state="std/spawn/loop"/>: the original enters this the moment the machine loads.
    if (machineAsset.defaultStateHash) {
        m_instantNextEnter = true;   // the original engine's first enter blends in 0
        enterState(*machineAsset.defaultStateHash);
        m_instantNextEnter = false;
    }
}

uint64_t AnimationStateMachine::resolveRedirect(uint64_t redirectHash) {
    ensureOwnLoaded();
    const auto r = m_redirectToState.find(redirectHash);
    if (r == m_redirectToState.end()) return 0;
    const auto a = m_stateToAnimName.find(r->second);
    if (a == m_stateToAnimName.end()) return 0;
    const auto p = m_animNameToPath.find(a->second);
    return p != m_animNameToPath.end() ? p->second : 0;
}

uint64_t AnimationStateMachine::resolveRedirectState(uint64_t redirectHash) {
    ensureOwnLoaded();
    const auto r = m_redirectToState.find(redirectHash);
    return r != m_redirectToState.end() ? r->second : 0;
}

uint64_t AnimationStateMachine::resolvePose(uint64_t poseHash) {
    ensureOwnLoaded();
    const auto pa = m_paramToAnim.find(poseHash);
    if (pa == m_paramToAnim.end()) return 0;
    const auto ap = m_animNameToPath.find(pa->second);
    return ap != m_animNameToPath.end() ? ap->second : 0;
}

uint64_t AnimationStateMachine::resolveName(uint64_t nameHash) {
    ensureOwnLoaded();
    const auto it = m_animNameToPath.find(nameHash);
    return it != m_animNameToPath.end() ? it->second : 0;
}

std::shared_ptr<const AnimationClip> AnimationStateMachine::loadClip(uint64_t pathHash) {
    if (s_clipResolver) return s_clipResolver(pathHash);
    if (const auto it = s_animClips.find(pathHash); it != s_animClips.end()) return it->second;
    if (auto bytes = readAsset(pathHash, animation::AnimationAssetKind::Clip);
        bytes && !bytes->empty()) {
        auto decoded = animation::decodeAnimationBytes(
            std::span<const uint8_t>(bytes->data(), bytes->size()));
        if (decoded.ok()) {
            auto clip = std::make_shared<AnimationClip>(std::move(decoded.clip));
            s_animClips[pathHash] = clip;
            return clip;
        }
    }
    return nullptr;
}

std::shared_ptr<const std::vector<IkModifier>> AnimationStateMachine::loadIkModifiers(uint64_t pathHash) {
    if (const auto it = s_ikModifiers.find(pathHash); it != s_ikModifiers.end()) return it->second;
    auto list = std::make_shared<std::vector<IkModifier>>();
    const auto bytes = readAsset(pathHash, animation::AnimationAssetKind::Definition);
    if (!bytes || bytes->empty()) return list;
    animation::AnimationDefinitionAsset definition;
    if (!animation::decodeAnimationDefinitionBytes(*bytes, definition)) return list;

    std::unordered_map<uint64_t, std::shared_ptr<const render::BoneMask>> blendSets;
    for (const auto& [nameHash, mask] : definition.blendSets)
        blendSets[nameHash] = std::make_shared<render::BoneMask>(mask);

    for (auto mod : definition.modifiers) {
        // Global parse serial (++counter at parse time) orders the animator list.
        mod.serial = ++s_modifierSerial;
        if (mod.kind == IkModifier::Kind::Mirror || !mod.bones.empty())
            list->push_back(std::move(mod));
    }
    s_blendSetsByDef[pathHash] = std::move(blendSets);
    if (definition.rootGroup)
        s_rootGroupsByDef[pathHash] = std::make_shared<RootGroup>(*definition.rootGroup);
    s_ikModifiers[pathHash] = list;
    return list;
}

std::shared_ptr<const RootGroup> AnimationStateMachine::rootGroup(bool retry) const {
    if (!m_definitionAsset) return nullptr;
    if (m_rootGroupDef == m_definitionAsset && (m_rootGroupCache || !retry)) return m_rootGroupCache;
    loadIkModifiers(m_definitionAsset);   // parses/caches the group flags from the same definition
    const auto it = s_rootGroupsByDef.find(m_definitionAsset);
    m_rootGroupDef = m_definitionAsset;
    m_rootGroupCache = it != s_rootGroupsByDef.end() ? it->second : nullptr;
    return m_rootGroupCache;
}

uint64_t AnimationStateMachine::rootBoneHash() const { return rootHashOf(rootGroup().get()); }

// ---- Modifiers ----

ModifierRecord& AnimationStateMachine::modifierRecord(uint64_t nameHash) {
    const auto it = m_modifiers.find(nameHash);
    if (it != m_modifiers.end()) return it->second;
    ModifierRecord rec;
    std::shared_ptr<const std::vector<IkModifier>> defs;
    const IkModifier* def = nullptr;
    if (m_definitionAsset) {
        defs = loadIkModifiers(m_definitionAsset);
        for (const auto& d : *defs) if (d.name == nameHash) { def = &d; break; }
    }
    rec.instance = std::make_shared<ModifierInstance>(std::move(defs), def);
    return m_modifiers.emplace(nameHash, std::move(rec)).first->second;
}

std::shared_ptr<ModifierInstance> AnimationStateMachine::getModifier(uint64_t nameHash) {
    return modifierRecord(nameHash).instance;
}

// Animator enable (allowDup = 0): a definition already in the
// list is simply faded back in from its current weight; otherwise the instance is inserted before
// the first entry with a larger definition parse serial, else appended.
void AnimationStateMachine::enableModifier(ModifierRecord& rec) {
    const float blend = rec.hasBlend ? rec.blend : ModifierInstance::kDefaultBlend;
    const auto& inst = rec.instance;
    if (!inst->def()) return;   // not declared by this rig's animation definition: inert
    for (const auto& existing : m_animatorModifiers) {
        if (existing->def() == inst->def()) { existing->fadeIn(blend); return; }
    }
    inst->fadeIn(blend);
    const auto pos = std::find_if(m_animatorModifiers.begin(), m_animatorModifiers.end(),
        [&](const std::shared_ptr<ModifierInstance>& e) { return e->def()->serial > inst->def()->serial; });
    m_animatorModifiers.insert(pos, inst);
}

// Per-record tick: want && !active -> enable; !want && active -> fade out EVERY animator
// instance of that definition; the one-shot blend flag is cleared on every record every tick.
void AnimationStateMachine::tickModifierRecords() {
    for (auto& [name, rec] : m_modifiers) {
        const bool want = rec.wanted();
        if (want && !rec.active) {
            enableModifier(rec);
            rec.active = true;
        } else if (!want && rec.active) {
            const float blend = rec.hasBlend ? rec.blend : ModifierInstance::kDefaultBlend;
            for (const auto& e : m_animatorModifiers)
                if (e->def() == rec.instance->def()) e->fadeOut(blend);
            rec.active = false;
        }
        rec.hasBlend = false;
    }
}

void AnimationStateMachine::runModifierPass(const std::function<void(ModifierInstance&)>& apply) {
    if (!m_modifierPassDue) return;
    m_modifierPassDue = false;
    std::erase_if(m_animatorModifiers, [](const std::shared_ptr<ModifierInstance>& e) { return e->finished(); });
    // Copy: an apply callback may call back into Lua and change the list through the machine.
    const auto list = m_animatorModifiers;
    for (const auto& inst : list) {
        inst->advanceFade(m_modifierPassDt);
        if (apply) apply(*inst);
    }
}

std::shared_ptr<const render::BoneMask> AnimationStateMachine::blendSetMask(
    uint64_t definitionHash, uint64_t blendSetNameHash) {
    if (!definitionHash || !blendSetNameHash) return nullptr;
    loadIkModifiers(definitionHash); // parses/caches blend sets from the same definition
    const auto def = s_blendSetsByDef.find(definitionHash);
    if (def == s_blendSetsByDef.end()) return nullptr;
    const auto it = def->second.find(blendSetNameHash);
    return it != def->second.end() ? it->second : nullptr;
}

void AnimationStateMachine::registerTestBlendSet(const std::string& name,
                                                 std::shared_ptr<const render::BoneMask> mask) {
    if (name.empty() || !mask) return;
    m_testBlendSets[Hash64::hashString(name, 0)] = std::move(mask);
}

AnimationStateMachine::SegmentInstance& AnimationStateMachine::segmentFor(uint64_t segmentHash) {
    auto it = m_segments.find(segmentHash);
    if (it != m_segments.end()) return it->second;
    m_segmentOrder.push_back(segmentHash);
    return m_segments[segmentHash];
}

MixStateInstance& AnimationStateMachine::segMix(SegmentInstance& seg) {
    if (auto* m = seg.instance ? seg.instance->asMix() : nullptr) return *m;
    auto owned = std::make_unique<MixStateInstance>();
    owned->setBehaviorOptions(m_behavior);
    auto* mix = owned.get();
    seg.instance = std::move(owned);
    return *mix;
}

bool AnimationStateMachine::segmentInstanceIsMix(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    return it != m_segments.end() && it->second.instance && it->second.instance->asMix() != nullptr;
}

bool AnimationStateMachine::segmentIsCrossfadingForTest(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    return it != m_segments.end()
        && (!it->second.outgoing.empty() || (it->second.instance && it->second.fadeIn.active()));
}

size_t AnimationStateMachine::segmentLayerCountForTest(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    if (it == m_segments.end()) return 0;
    return it->second.outgoing.size() + (it->second.instance ? 1 : 0);
}

float AnimationStateMachine::segmentFadeForTest(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    return it != m_segments.end() ? it->second.segFade.current : 0.f;
}

std::vector<std::pair<uint64_t, float>>
AnimationStateMachine::segmentLayersForTest(uint64_t segmentHash) const {
    std::vector<std::pair<uint64_t, float>> out;
    const auto it = m_segments.find(segmentHash);
    if (it == m_segments.end()) return out;
    for (const auto& layer : it->second.outgoing) out.emplace_back(layer.state, layer.fadeIn.current);
    if (it->second.instance) out.emplace_back(it->second.currentState, it->second.fadeIn.current);
    return out;
}

void AnimationStateMachine::fadeOutSegment(SegmentInstance& seg, float blend) {
    if (seg.instance)
        seg.outgoing.push_back({std::move(seg.instance), seg.currentState, seg.fadeIn});
    for (auto& layer : seg.outgoing) layer.fadeIn.startTo(0.f, blend);
    seg.segFade.startTo(0.f, blend);
    pruneDeadLayers(seg);
}

void AnimationStateMachine::pruneDeadLayers(SegmentInstance& seg) {
    std::erase_if(seg.outgoing, [](const OutgoingLayer& layer) {
        return !layer.instance || (layer.fadeIn.target == 0.f && layer.fadeIn.current == 0.f);
    });
}

float AnimationStateMachine::playPath(uint64_t pathHash, bool loop, float startSeconds) {
    if (!pathHash) return 0.f;
    auto clip = loadClip(pathHash);
    if (!clip) return 0.f;
    // No state context (a bare anim_play/menu-pose call) — plays into the base segment, same as the
    // pre-segment behaviour when there was only one layer. Route through the member model: a raw
    // blender layer would be dropped on the next MixStateInstance::advance() (which rebuilds the
    // blender from m_members via setMix), so it would never ramp in or advance.
    const float dur = clip->duration;
    MixMember member{std::move(clip), pathHash, "", 1.f, std::nullopt, true, nullptr, false,
                     m_nextPlayPathMemberId++};
    if (!m_nextPlayPathMemberId) ++m_nextPlayPathMemberId; // reserve 0 for an unset identity
    SegmentInstance& seg = segmentFor(kBaseSegment);
    segMix(seg).configure({std::move(member)}, loop);
    if (startSeconds > 0.f) segMix(seg).seekToSeconds(startSeconds);
    // No state, so no blend data: the bare clip asserts at full weight at once.
    seg.fadeIn = FadeRecord::at(1.f);
    seg.segFade.startTo(1.f, 0.f);
    return dur;
}

void AnimationStateMachine::queueCallbackKey(const std::string& className,
                                             const std::string& callback,
                                             const std::string& p1, const std::string& p2,
                                             const std::string& p3) const {
    AnimKeyEvent ev;
    ev.kind = AnimKeyEvent::Kind::Callback;
    ev.className = className;
    ev.callback = callback;
    ev.param1 = p1;
    ev.param2 = p2;
    ev.param3 = p3;
    queueKeyEvent(std::move(ev));
}

void AnimationStateMachine::fireExtensionKey(const AnimStateKey& key) const {
    if (key.extensionKey.empty()) return;
    m_extensions[Hash64::hashString(key.extensionKey, 0)] =
        Hash64::hashString(key.extensionValue, 0);
    AnimKeyEvent ev;
    ev.kind = AnimKeyEvent::Kind::Extension;
    ev.extensionKey = key.extensionKey;
    ev.extensionValue = key.extensionValue;
    queueKeyEvent(std::move(ev));
}

void AnimationStateMachine::fireKeys(uint64_t stateHash, AnimStateKey::At at,
                                     const std::string& triggerName) const {
    ensureTemplateChains();
    if (m_states.find(stateHash) == m_states.end()) return;
    if (const auto c = m_templateChains.find(stateHash); c != m_templateChains.end())
        for (const uint64_t tpl : c->second)   // outer -> inner
            fireKeysOf(tpl, at, triggerName);
    fireKeysOf(stateHash, at, triggerName);    // own keys last -> leaf wins on collision
}

void AnimationStateMachine::fireKeysOf(uint64_t stateHash, AnimStateKey::At at,
                                       const std::string& triggerName) const {
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return;
    for (const auto& k : it->second.keys) {
        if (k.at != at) continue;
        if (at == AnimStateKey::At::Trigger && k.trigger != triggerName) continue;
        if (!k.extensionKey.empty()) fireExtensionKey(k);
        if (!k.callback.empty())
            queueCallbackKey(k.className, k.callback, k.param1, k.param2, k.param3);
    }
}

void AnimationStateMachine::fireCrossedTriggerKeysForSegment(uint64_t segmentHash, uint64_t stateHash,
                                                              const StateInstance& triggerSource,
                                                              const StateInstance* expectedInstance,
                                                              uint64_t expectedGeneration,
                                                              bool) const {
    ensureTemplateChains();
    std::vector<uint64_t> keyStates;
    if (const auto chain = m_templateChains.find(stateHash); chain != m_templateChains.end())
        keyStates.insert(keyStates.end(), chain->second.begin(), chain->second.end());
    keyStates.push_back(stateHash);

    for (const uint64_t keyState : keyStates) {
        const auto state = m_states.find(keyState);
        if (state == m_states.end()) continue;
        for (const AnimStateKey& key : state->second.keys) {
            const auto stillOwnsState = [&]() {
                const auto live = m_segments.find(segmentHash);
                if (live == m_segments.end()) return false;
                return live->second.instance.get() == expectedInstance
                    && live->second.generation == expectedGeneration
                    && live->second.currentState == stateHash;
            };
            // Callbacks are queued, so nothing can replace the layer while this loop runs;
            // the check is kept so the dispatcher never reads a layer it does not own.
            if (!stillOwnsState()) return;
            if (key.at != AnimStateKey::At::Trigger || key.trigger.empty()
                || !triggerSource.crossedTrigger(Hash64::hashString(key.trigger, 0)))
                continue;
            if (!key.extensionKey.empty()) {
                fireExtensionKey(key);
                if (!stillOwnsState()) return;
            }
            if (!key.callback.empty())
                queueCallbackKey(key.className, key.callback, key.param1, key.param2, key.param3);

            // A callback may redirect this same segment. The original engine stops consuming the old state's
            // remaining event records once it no longer owns the segment.
            if (!stillOwnsState()) return;
        }
    }
}

void AnimationStateMachine::fireLeaveTailKeys(uint64_t stateHash, const StateInstance& inst) const {
    const TimedKeyTimeline t = inst.timedKeyTimeline();
    if (t.looping) return;
    const double from = inst.activeTimeFraction();
    if (from >= 1.0) return;
    ensureTemplateChains();
    std::vector<uint64_t> keyStates;
    if (const auto c = m_templateChains.find(stateHash); c != m_templateChains.end())
        keyStates.insert(keyStates.end(), c->second.begin(), c->second.end());
    keyStates.push_back(stateHash);
    const double duration = std::max(t.durationSeconds, 1e-4f);
    for (const uint64_t keyState : keyStates) {
        const auto state = m_states.find(keyState);
        if (state == m_states.end()) continue;
        for (const AnimStateKey& k : state->second.keys) {
            bool hit = false;
            if (k.at == AnimStateKey::At::Time) {
                double phase = k.time;
                if (k.timebase == AnimStateKey::Timebase::Frames)
                    phase = k.time / kAuthoredFramesPerSecond / duration;
                else if (k.timebase == AnimStateKey::Timebase::Seconds)
                    phase = k.time / duration;
                hit = phase >= from && phase < 1.0;
            } else if (k.at == AnimStateKey::At::Trigger && !k.trigger.empty()) {
                hit = inst.triggerInWindow(Hash64::hashString(k.trigger, 0), from, 1.0);
            }
            if (!hit) continue;
            if (!k.extensionKey.empty()) fireExtensionKey(k);
            if (!k.callback.empty())
                queueCallbackKey(k.className, k.callback, k.param1, k.param2, k.param3);
        }
    }
}

void AnimationStateMachine::fireTimedKeys(uint64_t segmentHash, uint64_t stateHash,
                                          uint64_t expectedGeneration, double beforeTraversal,
                                          double afterTraversal, float durationSeconds,
                                          bool looping) const {
    ensureTemplateChains();
    if (m_states.find(stateHash) == m_states.end() || afterTraversal <= beforeTraversal) return;

    struct TimedEvent {
        double traversal;
        size_t authoredOrder;
        AnimStateKey key;
    };
    std::vector<TimedEvent> events;
    std::vector<uint64_t> keyStates;
    if (const auto c = m_templateChains.find(stateHash); c != m_templateChains.end())
        keyStates.insert(keyStates.end(), c->second.begin(), c->second.end());
    keyStates.push_back(stateHash);

    size_t authoredOrder = 0;
    const float duration = std::max(durationSeconds, 1e-4f);
    for (const uint64_t keyState : keyStates) {
        const auto state = m_states.find(keyState);
        if (state == m_states.end()) continue;
        for (const auto& key : state->second.keys) {
            if (key.at != AnimStateKey::At::Time) continue;
            double markerPhase = key.time;
            if (key.timebase == AnimStateKey::Timebase::Frames) {
                const float markerSeconds = key.time / kAuthoredFramesPerSecond;
                markerPhase = static_cast<double>(markerSeconds) / static_cast<double>(duration);
            } else if (key.timebase == AnimStateKey::Timebase::Seconds) {
                markerPhase = static_cast<double>(key.time) / static_cast<double>(duration);
            }
            if (looping) {
                // In a loop, a marker at the duration aliases the next cycle's zero rather than
                // being a separate occurrence.
                if (!(markerPhase >= 0.0 && markerPhase < 1.0)) continue;
                double occurrence = std::ceil(beforeTraversal - markerPhase) + markerPhase;
                if (occurrence < beforeTraversal) occurrence += 1.0;
                for (; occurrence < afterTraversal; occurrence += 1.0)
                    events.push_back({occurrence, authoredOrder, key});
            } else if (markerPhase >= beforeTraversal && afterTraversal > markerPhase) {
                // A non-loop timeline dispatches each authored marker at most once. EmptyState's
                // traversal is deliberately unbounded, so its phase-1 end marker (and markers
                // beyond the nominal duration) remain reachable; MixState clamps at phase 1.
                events.push_back({markerPhase, authoredOrder, key});
            }
            ++authoredOrder;
        }
    }

    std::stable_sort(events.begin(), events.end(), [](const TimedEvent& a, const TimedEvent& b) {
        if (a.traversal != b.traversal) return a.traversal < b.traversal;
        return a.authoredOrder < b.authoredOrder;
    });

    for (const auto& event : events) {
        const auto stillOwnsState = [&]() {
            const auto live = m_segments.find(segmentHash);
            return live != m_segments.end() && live->second.currentState == stateHash
                && live->second.generation == expectedGeneration;
        };
        if (!stillOwnsState()) return;
        const AnimStateKey& k = event.key;
        if (!k.extensionKey.empty()) {
            fireExtensionKey(k);
            if (!stillOwnsState()) return;
        }
        if (!k.callback.empty())
            queueCallbackKey(k.className, k.callback, k.param1, k.param2, k.param3);
        if (!stillOwnsState()) return;
    }
}

void AnimationStateMachine::selectMixClips(uint64_t stateHash,
                                           std::vector<MixMember>& out) const {
    out.clear();
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return;
    const StateDef& d = it->second;
    const std::shared_ptr<const RootGroup> group = rootGroup(true);   // null = legacy root_point

    const auto pathOf = [this](uint64_t animName) -> uint64_t {
        if (const auto test = m_testAnimNameToPath.find(animName); test != m_testAnimNameToPath.end())
            return test->second;
        const auto ap = m_animNameToPath.find(animName);
        return ap != m_animNameToPath.end() ? ap->second : 0;
    };
    const auto clipOf = [this](uint64_t path) -> std::shared_ptr<const AnimationClip> {
        if (const auto test = m_testClips.find(path); test != m_testClips.end()) return test->second;
        return loadClip(path);
    };
    const auto excludesRootPointByName = [this](uint64_t animName) -> bool {
        if (m_testAnimNameToPath.contains(animName)) return false;
        const auto it = m_animExcludesRootPoint.find(animName);
        return it != m_animExcludesRootPoint.end() && it->second;
    };
    const auto excludesRootPoint = [&](const StateDef::StateAnim& anim) -> bool {
        // <anim blend_set="..no_root"> on the state itself, or the subset's blend_set for real rigs.
        return anim.excludesRoot || excludesRootPointByName(anim.name);
    };
    const auto blendSetNameOf = [this](const StateDef::StateAnim& anim) -> uint64_t {
        if (anim.blendSet) return anim.blendSet;                     // <anim blend_set> on the state
        const auto it = m_animBlendSetName.find(anim.name);          // else the subset's blend_set
        return it != m_animBlendSetName.end() ? it->second : 0;
    };
    const auto maskFor = [&](const StateDef::StateAnim& anim) {
        const uint64_t name = blendSetNameOf(anim);
        if (const auto test = m_testBlendSets.find(name); test != m_testBlendSets.end())
            return test->second;
        return AnimationStateMachine::blendSetMask(m_definitionAsset, name);
    };

    // Type="mix"/"mixloop" plays EVERY resolvable <anim> simultaneously; the per-member
    // weight (an <anim weight="expr">, unconditional = static 1) is re-evaluated every frame by the
    // MixStateInstance from the pushed param map, so this only resolves clips + carries metadata.
    for (size_t animIndex = 0; animIndex < d.anims.size(); ++animIndex) {
        const auto& a = d.anims[animIndex];
        const uint64_t path = pathOf(a.name);
        if (!path) continue;
        auto clip = clipOf(path);
        if (!clip) continue;
        MixMember m;
        m.clip = std::move(clip);
        m.clipId = path;
        m.weightExpr = a.weight ? a.weightExpression : std::string();
        if (a.weight) m.weightProgram = a.weightProgram;
        m.staticWeight = 1.f;
        m.fixedPhase = a.fixedTime;   // <anim time> is a normalized 0..1 phase
        m.timeProgram = a.timeProgram;
        m.contributesToLength = a.contributesToLength;
        m.mask = maskFor(a);
        m.excludeRootPoint = excludesRootPoint(a);
        m.rootGroup = group;
        m.memberId = authoredMemberId(stateHash, animIndex);
        out.push_back(std::move(m));
    }
    if (!out.empty()) return;

    // Nothing under <anim> resolved — fall back to the state's first-anim-name hash if it points at
    // a real clip. An all-zero weighted mix remains empty by design (no first-member pose latch).
    if (d.animName) {
        if (const uint64_t p = pathOf(d.animName)) {
            if (auto clip = clipOf(p)) {
                MixMember m;
                m.clip = std::move(clip);
                m.clipId = p;
                m.excludeRootPoint = excludesRootPointByName(d.animName);
                m.rootGroup = group;
                size_t animIndex = 0;
                while (animIndex < d.anims.size() && d.anims[animIndex].name != d.animName)
                    ++animIndex;
                m.memberId = authoredMemberId(stateHash, animIndex);
                out.push_back(std::move(m));
            }
        }
    }
}

void AnimationStateMachine::refreshMix(const SegmentInstance& seg, StateInstance& inst) const {
    // Only ever applied to a segment's CURRENT layer: the original engine's mix weights reach the
    // controllers from the current MixState::update alone, so a layer that is fading out keeps
    // the weights it had when it was left.
    // Variable table, last writer wins: registered defaults, machine globals (tick start),
    // then this segment's overrides (MixState::update step 3a, after `speed`).
    for (const auto& [hash, value] : m_registeredDefaults) inst.setParam(hash, value);
    for (const auto& [hash, value] : m_globals) inst.setParam(hash, value);
    for (const auto& [hash, value] : seg.overrides) inst.setParam(hash, value);
    inst.advance(0.f);
}

std::unordered_map<uint64_t, float> AnimationStateMachine::evalVars(const SegmentInstance* seg) const {
    std::unordered_map<uint64_t, float> vars = m_globals;
    if (seg)
        for (const auto& [hash, value] : seg->overrides) vars[hash] = value;
    return vars;
}

AnimationStateMachine::SegmentInstance* AnimationStateMachine::segmentOfState(uint64_t stateHash) {
    if (!stateHash) return nullptr;
    for (const uint64_t segHash : m_segmentOrder) {
        const auto it = m_segments.find(segHash);
        if (it != m_segments.end() && it->second.currentState == stateHash) return &it->second;
    }
    return nullptr;
}

const AnimationStateMachine::SegmentInstance* AnimationStateMachine::segmentOfState(uint64_t stateHash) const {
    return const_cast<AnimationStateMachine*>(this)->segmentOfState(stateHash);
}

void AnimationStateMachine::refreshSegment(SegmentInstance& seg) {
    // Weapon switches change these while a state is already running, so re-evaluate the segment's
    // member weights in place — no re-configure (that would snap the phase back to 0) and no
    // re-firing of enter keys, since we have not left the state. The member SET is stable for a given
    // state, so pushing the variables and re-sampling at the current phase is enough. A mid-state
    // all-zero mix (every weighted alternative now disabled) deliberately fades out — the "hold first
    // member" fallback is scoped to state entry only (see MixStateInstance::resample).
    if (!seg.currentState || !seg.instance) return;
    const auto it = m_states.find(seg.currentState);
    if (it == m_states.end()) return;
    // Only an unweighted single member is independent of the variables. A single authored
    // <anim weight="..."> can become active or inactive while its state remains selected.
    // Outgoing layers are deliberately not refreshed (see refreshMix).
    if (it->second.kind != StateDef::Kind::TimeBlend && it->second.anims.size() == 1
        && !it->second.anims.front().weight) return;
    refreshMix(seg, *seg.instance);
}

bool AnimationStateMachine::enterState(uint64_t stateHash, int depth, float startSeconds) {
    ensureOwnLoaded();
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return false;
    const StateDef& d = it->second;
    SegmentInstance& seg = segmentFor(d.segment);

    // Leave in the original engine: the outgoing state's <exit> keys are
    // dispatched AT LEAVE (queued), also when a crossfade follows. update()'s natural
    // completion and the no-clip forced exit set seg.exitFired before their own dispatch, so this
    // guard prevents a double fire. Re-entering the CURRENT state is an ordinary leave + enter:
    // there is no identity test.
    if (seg.currentState && !seg.exitFired)
        fireKeys(seg.currentState, AnimStateKey::At::Exit);

    // resolveBlendTime() needs the OUTGOING state — capture it before the assignment below.
    // Governing state: an enter on an EMPTY segment is governed by the first current
    // state up the <segment parent> chain; it is the blend source (<from>, <from_group>, then
    // <default blend>). With no governing state the blend-in is <default blend>.
    uint64_t prevState = seg.currentState;
    if (!prevState) {
        uint64_t parent = d.segment;
        for (size_t hops = 0; hops < m_segmentParent.size() + 1; ++hops) {
            const auto pit = m_segmentParent.find(parent);
            if (pit == m_segmentParent.end()) break;
            parent = pit->second;
            const auto ps = m_segments.find(parent);
            if (ps != m_segments.end() && ps->second.currentState) { prevState = ps->second.currentState; break; }
        }
    }
    // Transition blend: both leave and start resolve, on the same
    // segment, to the entering state's <from>/<from_group>/<default blend> against the previous
    // state. The instance's very first enter is instant.
    const float blend = m_instantNextEnter ? 0.f : resolveBlendTime(prevState, d);
    m_instantNextEnter = false;
    // Leave: every live layer of the segment and the segment record fade toward 0.
    fadeOutSegment(seg, blend);
    seg.currentState = stateHash;
    m_dirty = true;   // any transition marks the instance dirty (cleared after the tick)
    ++seg.generation;
    seg.exitFired = false;
    seg.speedOverridden = false;
    // TimeBlendState has no full_blend test in its start/update: never armed.
    seg.fullBlendState = d.kind == StateDef::Kind::TimeBlend ? 0 : stateHash;
    seg.fullBlendReady = false;
    // The exit alternative is chosen at ENTER; time-in-state restarts; a state entered
    // from inside the tick does not advance in that tick.
    seg.exitTarget = chooseExitAtEnter(stateHash);
    seg.elapsed = 0.f;
    seg.finished = seg.finishedNoExit = false;
    seg.enterTick = m_inTick ? m_tick : ~0ull;
    // Segment state reset: the override list is replaced by a copy of the entering
    // state's <param> defaults on EVERY enter (also a re-enter of the same state). The menu sets a
    // pose with play_redirect("idle_menu") + set_parameter(state, pose, 1) and NEVER zeroes the pose
    // it set last time; the reset is what stops the old pose blending in forever.
    seg.overrides = d.paramDefaults;
    // Remember which machine we are in: state names are namespaced by it ("fps/cuffed/idle"), and the
    // machine's template state carries the shared transitions.
    if (const size_t slash = d.name.find('/'); slash != std::string::npos)
        m_machineTemplate = Hash64::hashString(d.name.substr(0, slash), 0);
    fireKeys(stateHash, AnimStateKey::At::Enter);

    std::vector<MixMember> members;
    selectMixClips(stateHash, members);
    if (d.kind == StateDef::Kind::Single && !d.anims.empty()) {
        // SingleState: ONE <anim> is picked at enter by weighted random over
        // atof(weight) (default 1) — expression weights are NOT evaluated — and plays at full weight.
        // Running sum > lcg*2^-32*total, else the last entry.
        float total = 0.f;
        for (const auto& a : d.anims) total += a.weightExpression.empty() ? 1.f : atofLike(a.weightExpression);
        const float threshold = static_cast<float>(nativeAnimLcgNext()) * 2.3283064e-10f * total;
        size_t picked = d.anims.size() - 1;
        float running = 0.f;
        for (size_t i = 0; i < d.anims.size(); ++i) {
            running += d.anims[i].weightExpression.empty() ? 1.f : atofLike(d.anims[i].weightExpression);
            if (running > threshold) { picked = i; break; }
        }
        const uint64_t pickedId = authoredMemberId(stateHash, picked);
        std::vector<MixMember> single;
        for (auto& m : members)
            if (m.memberId == pickedId) {
                m.weightExpr.clear();
                m.staticWeight = 1.f;
                single.push_back(std::move(m));
                break;
            }
        members = std::move(single);   // picked clip unresolved -> no pose (empty state path)
    }
    if (!members.empty()) {
        std::unique_ptr<MixStateInstance> incoming;
        if (d.kind == StateDef::Kind::TimeBlend) {
            // TimeBlendState: every member is a frozen controller; apply runs at start.
            auto timeBlend = std::make_unique<TimeBlendStateInstance>();
            timeBlend->setBehaviorOptions(m_behavior);
            timeBlend->configureTimeBlend(std::move(members), d.fixedLength, d.timeOverride);
            incoming = std::move(timeBlend);
        } else {
            incoming = std::make_unique<MixStateInstance>();
            incoming->setBehaviorOptions(m_behavior);
            incoming->configure(std::move(members), d.loop);
        }
        incoming->setSpeed(evalStateSpeed(d, &seg));
        refreshMix(seg, *incoming);         // push params, evaluate weights, sample at phase 0
        // play_state/play_redirect at_time (seconds): seek after weights/duration are
        // known, before the first update; keys/traversal start from the wrapped phase.
        if (startSeconds > 0.f) incoming->seekToSeconds(startSeconds);
        seg.instance = std::move(incoming);
        // Start: the new layer fades in 0 -> 1 and the segment record is re-targeted
        // to 1, both over the blend-in. A segment record still at 1 therefore stays at 1; an empty
        // segment fades in over the lower ones.
        seg.fadeIn = FadeRecord::at(0.f);
        seg.fadeIn.startTo(1.f, blend);
        seg.segFade.startTo(1.f, blend);
        return true;
    }

    // Empty/emptyloop is a real state instance with a clock but no pose. The original engine's EmptyState starts no
    // controller, so nothing re-targets the segment record: the outgoing layers and the segment
    // fade out over the blend and the lower segments show through.
    seg.instance = std::make_unique<EmptyStateInstance>(d.loop);
    seg.instance->setSpeed(evalStateSpeed(d, &seg));
    seg.fadeIn = FadeRecord::at(1.f);

    // No clip we can resolve. A looping state just holds; a one-shot state would otherwise stall the
    // whole chain (its <exit> never fires), so hand straight over — bounded so a cyclic <exit> chain
    // in the data can't recurse without end.
    // pickExitState advances the process-global LCG for weighted <exit> — only draw when the
    // result can actually be consumed (a non-looping state), or a looping state burns a pick it
    // never uses and skews the next weighted exit elsewhere.
    if (!d.loop && depth < 8) {
        const uint64_t forcedExit = seg.exitTarget;
        if (forcedExit) {
            seg.exitFired = true;
            fireKeys(stateHash, AnimStateKey::At::Exit);
            if (seg.currentState == stateHash) return enterState(forcedExit, depth + 1);
        }
    }
    return true;
}

const std::string& AnimationStateMachine::currentStateName() const {
    static const std::string empty;
    const auto sit = m_segments.find(kBaseSegment);
    if (sit == m_segments.end() || !sit->second.currentState) return empty;
    const auto it = m_states.find(sit->second.currentState);
    return it != m_states.end() ? it->second.name : empty;
}

uint64_t AnimationStateMachine::segmentState(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    return it != m_segments.end() ? it->second.currentState : 0;
}

bool AnimationStateMachine::currentStateAuthorsFullBodyRoot() const {
    for (const auto& [segHash, seg] : m_segments) {
        if (!seg.currentState) continue;
        const auto it = m_states.find(seg.currentState);
        if (it == m_states.end()) continue;
        for (const auto& a : it->second.anims)
            if (a.fullBodyRoot) return true;
    }
    return false;
}

void AnimationStateMachine::setAnimationTimeAllSegments(float fraction) {
    for (auto& [segmentHash, segment] : m_segments)
        if (segment.instance) segment.instance->setTimeFraction(fraction);
}

// ---- State speed -------------------------------------------------------------------------

float AnimationStateMachine::stateSpeed(uint64_t stateHash) const {
    if (!stateHash) return 1.f;
    for (const auto& [segHash, seg] : m_segments)
        if (seg.currentState == stateHash && seg.instance)
            return seg.instance->speed();
    return 1.f;
}

float AnimationStateMachine::evalStateSpeed(const StateDef& d, const SegmentInstance* seg) const {
    // The `speed` variable inside the speed expression itself is the table's last-written value;
    // INFERRED 1 (its registered default) here. Variables: globals + own overrides (see the header
    // comment on the last-writer-wins table).
    return d.speedProgram ? d.speedProgram->eval(evalVars(seg), 1.f, &m_registeredDefaults) : d.speed;
}

void AnimationStateMachine::setStateSpeed(uint64_t stateHash, float speed) {
    if (!stateHash) return;
    for (auto& [segHash, seg] : m_segments)
        if (seg.currentState == stateHash && seg.instance) {
            seg.instance->setSpeed(speed);
            seg.speedOverridden = true;   // the per-frame expression stops writing
            return;
        }
}

void AnimationStateMachine::ensureStateIndex() const {
    if (m_stateIndexBuilt) return;
    m_stateIndexBuilt = true;
    m_stateIndex.clear();
    m_stateIndex.reserve(m_states.size());
    for (const auto& [hash, def] : m_states) m_stateIndex.push_back(hash);
    std::sort(m_stateIndex.begin(), m_stateIndex.end());
}

void AnimationStateMachine::ensureTemplateChains() const {
    if (m_templateChainsBuilt) return;
    m_templateChains.clear();
    for (const auto& [stateHash, def] : m_states) {
        std::vector<uint64_t> chain;
        const std::string& n = def.name;
        // every strict path-segment prefix, shortest first
        for (size_t slash = n.find('/'); slash != std::string::npos; slash = n.find('/', slash + 1)) {
            const uint64_t ph = core::math::Hash64::hashString(n.substr(0, slash), 0);
            const auto it = m_states.find(ph);
            if (it != m_states.end() && it->second.isTemplate)
                chain.push_back(ph);
        }
        // Nit: don't insert empty-chain entries — readers treat "not found" as "empty".
        if (!chain.empty())
            m_templateChains[stateHash] = std::move(chain);
    }
    m_templateChainsBuilt = true;
}

float AnimationStateMachine::resolveBlendTime(uint64_t fromStateHash, const StateDef& to) const {
    // Blend resolution order:
    //   1. <from name> exact match, searched in the state and then its template parents;
    //   2. <from_group> tree: deepest '/'-prefix of the previous state's name;
    //   3. the tree root = the state's <default blend>.
    if (const auto it = to.blendFrom.exact.find(fromStateHash); it != to.blendFrom.exact.end())
        return it->second;
    ensureTemplateChains();
    const uint64_t toHash = Hash64::hashString(to.name, 0);
    if (const auto chain = m_templateChains.find(toHash); chain != m_templateChains.end())
        for (auto rit = chain->second.rbegin(); rit != chain->second.rend(); ++rit) {
            const auto tpl = m_states.find(*rit);
            if (tpl == m_states.end()) continue;
            if (const auto e = tpl->second.blendFrom.exact.find(fromStateHash);
                e != tpl->second.blendFrom.exact.end())
                return e->second;
        }
    // Inherited <default blend>: an absent/default-less state falls back to the closest template
    // ancestor that authored one (e.g. every civilian leaf inherits the civilian template's 7-frame
    // default). An explicit <default blend="0"/> stops the walk with a hard cut.
    auto inheritedDefaultBlend = [&]() -> float {
        if (to.hasDefaultBlend) return to.defaultBlend;
        if (const auto chain = m_templateChains.find(toHash); chain != m_templateChains.end())
            for (auto rit = chain->second.rbegin(); rit != chain->second.rend(); ++rit) {
                const auto tpl = m_states.find(*rit);
                if (tpl != m_states.end() && tpl->second.hasDefaultBlend)
                    return tpl->second.defaultBlend;
            }
        return 0.f;
    };
    const auto fs = m_states.find(fromStateHash);
    if (fs == m_states.end()) return inheritedDefaultBlend();
    const std::string& n = fs->second.name;
    // <from_group> is inherited through the template chain too. Precedence: the target's own
    // groups, then the closest template parent, outermost last; within one state the LONGEST
    // '/'-prefix match wins. A matched entry's zero value is an authored hard cut and must be
    // returned (not replaced by the default).
    auto groupBlendIn = [&](const StateDef& def, float& out) -> bool {
        float best = 0.f;
        size_t bestLen = 0;
        bool matched = false;
        // Every '/'-delimited prefix of the from state's name, including the full name.
        for (size_t i = 1; i <= n.size(); ++i) {
            if (i != n.size() && n[i] != '/') continue;
            if (matched && i <= bestLen) continue;
            const uint64_t ph = Hash64::hashString(n.substr(0, i), 0);
            for (const auto& [gh, secs] : def.blendFrom.groups)
                if (gh == ph) { best = secs; bestLen = i; matched = true; break; }
        }
        if (matched) out = best;
        return matched;
    };
    float seconds = 0.f;
    if (groupBlendIn(to, seconds)) return seconds;
    if (const auto chain = m_templateChains.find(toHash); chain != m_templateChains.end())
        for (auto rit = chain->second.rbegin(); rit != chain->second.rend(); ++rit) {
            const auto tpl = m_states.find(*rit);
            if (tpl == m_states.end()) continue;
            if (groupBlendIn(tpl->second, seconds)) return seconds;
        }
    return inheritedDefaultBlend();
}

float AnimationStateMachine::segmentBlendDurationForTest(uint64_t segmentHash) const {
    const auto it = m_segments.find(segmentHash);
    return it != m_segments.end() && it->second.instance ? it->second.fadeIn.dur : 0.f;
}

PoseFrame AnimationStateMachine::segmentPoseFrameForTest(uint64_t segmentHash) const {
    PoseFrame f;
    const auto it = m_segments.find(segmentHash);
    if (it != m_segments.end()) evaluateSegment(it->second, f);
    return f;
}

float AnimationStateMachine::blendTimeForTest(uint64_t fromStateHash, uint64_t toStateHash) const {
    const auto it = m_states.find(toStateHash);
    if (it == m_states.end()) return 0.f;
    return resolveBlendTime(fromStateHash, it->second);
}

std::vector<uint64_t> AnimationStateMachine::templateChainForTest(uint64_t stateHash) const {
    ensureTemplateChains();
    const auto it = m_templateChains.find(stateHash);
    return it != m_templateChains.end() ? it->second : std::vector<uint64_t>{};
}

int AnimationStateMachine::stateNameToIndex(uint64_t nameHash) {
    ensureOwnLoaded();
    ensureStateIndex();
    const auto it = std::lower_bound(m_stateIndex.begin(), m_stateIndex.end(), nameHash);
    if (it != m_stateIndex.end() && *it == nameHash) return static_cast<int>(it - m_stateIndex.begin());
    return -1;
}

uint64_t AnimationStateMachine::indexToStateName(int index) {
    ensureOwnLoaded();
    ensureStateIndex();
    if (index < 0 || static_cast<size_t>(index) >= m_stateIndex.size()) return 0;
    return m_stateIndex[static_cast<size_t>(index)];
}

void AnimationStateMachine::loadStatesAssetBytes(std::span<const uint8_t> bytes) {
    animation::ParsedStatesAsset asset;
    std::unordered_set<uint64_t> existing;
    for (const auto& [hash, def] : m_states) existing.insert(hash);
    animation::StateParseContext context{&m_declaredNames, &m_registeredDefaults, &existing};
    if (!animation::decodeAnimationStatesBytes(bytes, context, nullptr, asset)) return;
    applyParsedStates(asset);
    m_stateIndexBuilt = false;  // invalidate the cached sorted index — new states may have arrived
}

void AnimationStateMachine::registerStatesAssetBytesForTest(std::span<const uint8_t> bytes) {
    animation::ParsedStatesAsset asset;
    std::unordered_set<uint64_t> existing;
    for (const auto& [hash, def] : m_states) existing.insert(hash);
    animation::StateParseContext context{&m_declaredNames, &m_registeredDefaults, &existing};
    if (!animation::decodeAnimationStatesBytes(bytes, context, nullptr, asset)) return;
    applyParsedStates(asset);
    // Deliberately no trailing m_stateIndexBuilt reset here — see the header doc comment.
}

void AnimationStateMachine::registerSubsetAssetBytesForTest(std::span<const uint8_t> bytes) {
    (void)registerSubsetBytes(bytes);
}

void AnimationStateMachine::registerTestClip(const std::string& name, uint64_t pathHash, float duration) {
    if (name.empty() || !pathHash) return;
    auto clip = std::make_shared<AnimationClip>();
    clip->duration = duration;
    m_testAnimNameToPath[Hash64::hashString(name, 0)] = pathHash;
    m_testClips[pathHash] = std::move(clip);
}

void AnimationStateMachine::registerTestClip(const std::string& name, uint64_t pathHash, float duration,
                                             std::vector<AnimationTrack> tracks) {
    if (name.empty() || !pathHash) return;
    auto clip = std::make_shared<AnimationClip>();
    clip->duration = duration;
    clip->tracks = std::move(tracks);
    m_testAnimNameToPath[Hash64::hashString(name, 0)] = pathHash;
    m_testClips[pathHash] = std::move(clip);
}

void AnimationStateMachine::registerTestClip(const std::string& name, uint64_t pathHash, float duration,
                                             std::vector<AnimationTrack> tracks,
                                             std::vector<AnimationTrigger> triggers) {
    if (name.empty() || !pathHash) return;
    auto clip = std::make_shared<AnimationClip>();
    clip->duration = duration;
    clip->tracks = std::move(tracks);
    clip->triggers = std::move(triggers);
    m_testAnimNameToPath[Hash64::hashString(name, 0)] = pathHash;
    m_testClips[pathHash] = std::move(clip);
}

uint64_t AnimationStateMachine::pickTransitionAlt(
    const std::vector<StateDef::TransitionAlt>& alts, const SegmentInstance* owner) const {
    // One alternative -> it; otherwise one LCG draw r in [0,1), running
    // sums of the evaluated weights, first alternative whose sum reaches r*total AND exceeds the
    // previous sum (zero-weight alternatives are never chosen); none -> the first one.
    if (alts.empty()) return 0;
    if (alts.size() == 1) return alts.front().target;
    const float r = static_cast<float>(nativeAnimLcgNext()) * 2.3283064e-10f;
    // Variable table: all machine globals, then the overrides of the segment that owns
    // the redirecting state.
    const std::unordered_map<uint64_t, float> vars = evalVars(owner);
    std::vector<float> cumulative;
    cumulative.reserve(alts.size());
    float sum = 0.f;
    for (const auto& alt : alts) {
        if (alt.weightExpr.empty()) sum += 1.f;
        else if (alt.weightProgram) sum += alt.weightProgram->eval(vars, 1.f, &m_registeredDefaults);
        else sum += evalWeightExpr(alt.weightExpr, vars);
        cumulative.push_back(sum);
    }
    const float threshold = r * sum;
    for (size_t i = 0; i < alts.size(); ++i)
        if (cumulative[i] >= threshold && (i == 0 || cumulative[i] > cumulative[i - 1]))
            return alts[i].target;
    return alts.front().target;
}

uint64_t AnimationStateMachine::transitionFrom(uint64_t redirectHash) const {
    ensureTemplateChains();
    for (const uint64_t seg : m_segmentOrder) {
        const auto sit = m_segments.find(seg);
        if (sit == m_segments.end() || !sit->second.currentState) continue;
        const auto it = m_states.find(sit->second.currentState);
        if (it == m_states.end()) continue;
        // 1. the state's own <to>
        if (const auto t = it->second.transitions.find(redirectHash); t != it->second.transitions.end())
            return pickTransitionAlt(t->second, &sit->second);
        // 2. its template ancestors, inner -> outer (most specific wins)
        const auto c = m_templateChains.find(sit->second.currentState);
        if (c != m_templateChains.end())
            for (auto rit = c->second.rbegin(); rit != c->second.rend(); ++rit) {
                const auto tit = m_states.find(*rit);
                if (tit == m_states.end()) continue;
                if (const auto t = tit->second.transitions.find(redirectHash); t != tit->second.transitions.end())
                    return pickTransitionAlt(t->second, &sit->second);
            }
    }
    // 3. unchanged fallback: the first-path-segment machine template. No state redirects here;
    // INFERRED owner = the segment of the first alternative's target if it has a current state.
    const auto it = m_states.find(m_machineTemplate);
    if (it != m_states.end()) {
        const auto t = it->second.transitions.find(redirectHash);
        if (t != it->second.transitions.end()) {
            const SegmentInstance* owner = nullptr;
            if (!t->second.empty())
                if (const auto ts = m_states.find(t->second.front().target); ts != m_states.end())
                    if (const auto os = m_segments.find(ts->second.segment);
                        os != m_segments.end() && os->second.currentState)
                        owner = &os->second;
            return pickTransitionAlt(t->second, owner);
        }
    }
    return 0;
}

uint64_t AnimationStateMachine::pickExitState(uint64_t stateHash) const {
    ensureTemplateChains();
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return 0;
    // Multiple authored <exit> alternatives: pick one by weighted random at exit time.
    if (it->second.exits.size() > 1) return weightedExitPick(it->second.exits);
    if (it->second.exitState) return it->second.exitState;
    const auto c = m_templateChains.find(stateHash);
    if (c != m_templateChains.end())
        for (auto rit = c->second.rbegin(); rit != c->second.rend(); ++rit) {
            const auto tit = m_states.find(*rit);
            if (tit != m_states.end()) {
                // A template ancestor can itself author weighted <exit> alternatives — inherit
                // the distribution, not just alternative #1 (tit->second.exitState).
                if (tit->second.exits.size() > 1) return weightedExitPick(tit->second.exits);
                if (tit->second.exitState) return tit->second.exitState;
            }
        }
    return 0;
}

uint64_t AnimationStateMachine::chooseExitAtEnter(uint64_t stateHash) const {
    // The parser appends each <exit name> int(weight) times
    // (default weight 1), and State::enter picks ONE entry
    // uniformly: idx = (int)(lcg * 2^-32 * count).
    // PetrolEngine extension kept from earlier work: a state with no own <exit> inherits the nearest
    // template ancestor's list (exit-list inheritance in the original engine was not traced).
    ensureTemplateChains();
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return 0;
    const std::vector<std::pair<uint64_t, float>>* exits = &it->second.exits;
    if (exits->empty()) {
        const auto c = m_templateChains.find(stateHash);
        if (c != m_templateChains.end())
            for (auto rit = c->second.rbegin(); rit != c->second.rend(); ++rit) {
                const auto tit = m_states.find(*rit);
                if (tit != m_states.end() && !tit->second.exits.empty()) { exits = &tit->second.exits; break; }
            }
    }
    if (exits->empty()) return 0;
    std::vector<uint64_t> expanded;
    for (const auto& [name, weight] : *exits) {
        const int copies = static_cast<int>(weight);   // atoi truncation
        for (int i = 0; i < copies; ++i) expanded.push_back(name);
    }
    if (expanded.empty()) return 0;
    if (expanded.size() == 1) return expanded.front();
    const uint32_t draw = nativeAnimLcgNext();
    const auto idx = static_cast<size_t>(static_cast<double>(draw) * 2.328306436538696e-10
                                         * static_cast<double>(expanded.size()));
    return expanded[std::min(idx, expanded.size() - 1)];
}

float AnimationStateMachine::exitBlendSeconds(uint64_t fromState, uint64_t toState) const {
    // An exit on the SAME primary segment uses the incoming
    // state's blend-in from the leaving state (<from>, <from_group>, <default blend>).
    const auto from = m_states.find(fromState);
    const auto to = m_states.find(toState);
    if (from == m_states.end() || to == m_states.end()) return 0.f;
    // Cross-segment: the leaving state's <to> record blend_out; records are initialised from the
    // state's <default> record and no shipped <to> authors
    // its own blend_out, so this is the leaving state's <default blend_out>.
    if (from->second.segment != to->second.segment) return from->second.defaultBlendOut;
    return resolveBlendTime(fromState, to->second);
}

void AnimationStateMachine::releaseSegment(SegmentInstance& seg) {
    const uint64_t state = seg.currentState;
    if (!state) return;
    seg.exitFired = true;
    fireKeys(state, AnimStateKey::At::Exit);
    if (seg.currentState != state) return;
    // Leave toward no state: blend = the leaving state's
    // <default blend_out>; the layers and the segment fade
    // out over it instead of vanishing.
    const auto def = m_states.find(state);
    fadeOutSegment(seg, def != m_states.end() ? def->second.defaultBlendOut : 0.f);
    seg.currentState = 0;
    seg.finished = seg.finishedNoExit = false;
}

void AnimationStateMachine::flushKeyEvents() {
    // Flush behavior: the queue is swapped out ONCE and only that batch runs. Events queued while
    // it runs stay queued for the next flush point — unless the handler itself goes through a
    // flushing entry point (e.g. triggerTransition/playRedirect), whose own nested flush runs them
    // immediately, matching the original nested-call ordering.
    std::vector<AnimKeyEvent> batch;
    batch.swap(m_keyQueue);
    for (const auto& ev : batch)
        if (m_keyEventCb) m_keyEventCb(ev);
}

uint64_t AnimationStateMachine::playRedirect(uint64_t redirectHash, float startSeconds) {
    FlushOnReturn flushOnReturn{*this};
    ensureOwnLoaded();
    // Resolution order matters. <to> entries are STATE-LOCAL: `equip` is fps/equip from the template
    // but fps/cuffed/idle while cuffed, and `unequip` is fps/unequip vs fps/cuffed/rescued.
    uint64_t stateHash = transitionFrom(redirectHash);
    if (!stateHash && m_states.count(redirectHash)) stateHash = redirectHash;  // names a state outright
    if (!stateHash) stateHash = resolveRedirectState(redirectHash);           // this rig's <to> table
    // <block name="X"/>: while any active segment's current state lists this redirect NAME (primary)
    // or its resolved target STATE in <block>, the redirect is a no-op. This returns BEFORE
    // enterState, so no crossfade opens and no <exit> keys (immediate or deferred) fire.
    for (const uint64_t seg : m_segmentOrder) {
        const auto sit = m_segments.find(seg);
        if (sit == m_segments.end() || !sit->second.currentState) continue;
        const auto st = m_states.find(sit->second.currentState);
        if (st == m_states.end()) continue;
        for (const uint64_t b : st->second.blocks)
            if (b == redirectHash || (stateHash && b == stateHash)) return 0;
    }
    if (stateHash && enterState(stateHash, 0, startSeconds)) return stateHash;
    // Fallback: a bare subset/anim name with no state behind it — keep the old looping behaviour,
    // since without a state record there is no `type` telling us whether it should repeat.
    uint64_t p = resolveRedirect(redirectHash);
    if (!p) p = resolveName(redirectHash);
    if (p) {
        SegmentInstance& seg = segmentFor(kBaseSegment);
        seg.currentState = 0;
        seg.exitFired = false;
        playPath(p, true, startSeconds);
        return redirectHash;
    }
    return 0;
}

uint64_t AnimationStateMachine::playState(uint64_t stateHash, float startSeconds) {
    FlushOnReturn flushOnReturn{*this};
    ensureOwnLoaded();
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return 0;
    const uint64_t segment = it->second.segment;
    if (!enterState(stateHash, 0, startSeconds)) return 0;
    return segmentState(segment);
}

namespace {
    // Process-wide view of the play_raw states of each machine definition (keyed by machine file).
    struct SharedRawStates {
        struct Entry { uint64_t version = 0; StateDef def; float t = 0.f; };
        uint64_t version = 0;
        std::map<uint64_t, Entry> entries;   // latest raw state per name (stateMap overwrite)
        std::vector<uint64_t> names;         // name list: one entry per play_raw call
    };
    std::mutex s_rawMutex;
    std::map<uint64_t, SharedRawStates> s_rawByMachine;
}

void AnimationStateMachine::installRawState(uint64_t nameHash, StateDef def, float tDefault) {
    if (def.kind == StateDef::Kind::TimeBlend)   // create variable `t` if absent
        VarScope{m_declaredNames, m_registeredDefaults}.registerName(Hash64::hashString("t", 0), tDefault);
    m_states[nameHash] = std::move(def);
    m_stateIndexBuilt = false;
    m_templateChainsBuilt = false;
}

void AnimationStateMachine::syncSharedRawStates() {
    if (!m_machineFile) return;
    std::lock_guard<std::mutex> lock(s_rawMutex);
    const auto reg = s_rawByMachine.find(m_machineFile);
    if (reg == s_rawByMachine.end()) return;
    std::vector<std::pair<uint64_t, const SharedRawStates::Entry*>> fresh;
    for (const auto& [name, entry] : reg->second.entries)
        if (entry.version > m_rawVersionSeen) fresh.emplace_back(name, &entry);
    std::sort(fresh.begin(), fresh.end(),
              [](const auto& a, const auto& b) { return a.second->version < b.second->version; });
    for (const auto& [name, entry] : fresh) installRawState(name, entry->def, entry->t);
    m_rawVersionSeen = reg->second.version;
    for (; m_rawNamesSeen < reg->second.names.size(); ++m_rawNamesSeen)
        m_stateNames.push_back(reg->second.names[m_rawNamesSeen]);
}

uint64_t AnimationStateMachine::playRaw(uint64_t nameHash, const RawStateParams& params,
                                        const std::string& displayName) {
    if (!m_enabled) return 0;   // disabled machine returns Idstring("")
    FlushOnReturn flushOnReturn{*this};
    ensureOwnLoaded();
    syncSharedRawStates();   // adopt what other instances published first, so ours wins over it

    // createRawState: only exactly "once"/"loop" pick SingleState.
    StateDef d;
    d.name = displayName;
    d.loop = params.type == "loop";
    d.kind = (params.type == "once" || params.type == "loop") ? StateDef::Kind::Single
                                                              : StateDef::Kind::TimeBlend;
    d.segment = kBaseSegment;   // occupies every segment; segment 0 is primary
    d.speed = 1.f;              // speed program "1"; blend / blend_out stay at 0
    d.animName = nameHash;
    StateDef::StateAnim member;
    member.name = nameHash;     // the clip is the state's own name
    d.anims.push_back(member);
    float tDefault = 0.f;
    if (d.kind == StateDef::Kind::TimeBlend) {
        tDefault = params.t;
        const uint64_t tHash = Hash64::hashString("t", 0);
        VarScope scope{m_declaredNames, m_registeredDefaults};
        scope.registerName(tHash, tDefault);   // must precede compile: unknown identifiers are dropped
        d.anims.front().timeProgram = scope.compile("t");
        d.paramDefaults.emplace_back(tHash, tDefault);   // every enter seeds the segment override t
        d.timeOverride = std::make_shared<TimeBlendOverride>();   // fresh cell, never a previous raw state's
    }
    // Clip record: created with `blend_set` only when absent, else reused as is.
    if (!m_testAnimNameToPath.contains(nameHash) && !m_animNameToPath.contains(nameHash)) {
        m_animNameToPath[nameHash] = nameHash;   // file = name
        if (params.blendSet) m_animBlendSetName[nameHash] = params.blendSet;
    }

    // Register on the definition: stateMap overwrite + name appended again.
    installRawState(nameHash, d, tDefault);
    m_stateNames.push_back(nameHash);
    if (m_machineFile) {
        std::lock_guard<std::mutex> lock(s_rawMutex);
        SharedRawStates& reg = s_rawByMachine[m_machineFile];
        reg.entries[nameHash] = {++reg.version, std::move(d), tDefault};
        reg.names.push_back(nameHash);
        m_rawVersionSeen = reg.version;
        m_rawNamesSeen = reg.names.size();
    }

    // Enter through the play path (delay 0, no <to> entry -> direct switch, blend 0 -> snap). The
    // base segment is left/entered by enterState; every other occupied segment is left as well.
    if (!enterState(nameHash)) return 0;
    for (const uint64_t segHash : m_segmentOrder) {
        if (segHash == kBaseSegment) continue;
        SegmentInstance& seg = m_segments[segHash];
        if (!seg.currentState) continue;
        if (!seg.exitFired) fireKeys(seg.currentState, AnimStateKey::At::Exit);
        fadeOutSegment(seg, 0.f);
        seg.currentState = 0;
        seg.exitFired = false;
        seg.finished = seg.finishedNoExit = false;
    }
    return nameHash;
}

bool AnimationStateMachine::isPlaying(uint64_t stateHash) const {
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return false;
    const auto seg = m_segments.find(it->second.segment);
    return seg != m_segments.end() && seg->second.currentState == stateHash;
}

std::vector<uint64_t> AnimationStateMachine::stateNames() {
    ensureOwnLoaded();
    return m_stateNames;
}

std::string AnimationStateMachine::stateName(uint64_t stateHash) {
    ensureOwnLoaded();
    const auto it = m_states.find(stateHash);
    return it != m_states.end() ? it->second.name : std::string{};
}

bool AnimationStateMachine::hasState(uint64_t stateHash) {
    ensureOwnLoaded();
    return m_states.contains(stateHash);
}

std::vector<uint64_t> AnimationStateMachine::stateAnimations(uint64_t stateHash) {
    ensureOwnLoaded();
    std::vector<uint64_t> out;
    const auto it = m_states.find(stateHash);
    if (it == m_states.end()) return out;
    switch (it->second.kind) {
        case StateDef::Kind::Single: case StateDef::Kind::Mix: case StateDef::Kind::TimeBlend:
            for (const auto& a : it->second.anims) out.push_back(a.name);
            break;
        default: break;   // other kinds: an empty table
    }
    return out;
}

void AnimationStateMachine::setParameter(const std::string& pose, uint64_t poseHash) {
    const uint64_t pathHash = resolvePose(poseHash);
    if (!pathHash) return; // not a known blend pose -> ignore (numeric/other params)
    // Mixloop blends the weapon stance with subtle generic-idle layers. With one clip set
    // we can't layer, so latch the weapon stance (rifle/pistol/saw/shotgun/akimbo) and ignore the
    // generic idle poses while it's active, otherwise the lone generic clip drops the weapon.
    const bool isStance =
        pose.find("rifle") != std::string::npos || pose.find("pistol") != std::string::npos ||
        pose.find("saw") != std::string::npos || pose.find("shotgun") != std::string::npos ||
        pose.find("akimbo") != std::string::npos;
    if (isStance) m_hasStance = true;
    else if (m_hasStance) return;
    playPath(pathHash, true);
}

bool AnimationStateMachine::setGlobal(const std::string& name, float value) {
    if (name.empty()) return false;
    ensureOwnLoaded();   // the declared <global> list comes from the machine file
    const auto it = m_globals.find(Hash64::hashString(name, 0));
    if (it == m_globals.end()) return false;   // existing entries only
    m_dirty = true;
    it->second = value;   // weights are re-evaluated by the next tick's Mix update (dirty)
    return true;
}

bool AnimationStateMachine::setGlobalSoft(const std::string& name, float value, float blend) {
    if (name.empty()) return false;
    ensureOwnLoaded();
    const auto it = m_globals.find(Hash64::hashString(name, 0));
    if (it == m_globals.end()) return false;
    return setGlobal(name, (1.f - blend) * it->second + blend * value);
}

std::shared_ptr<TimeBlendOverride> AnimationStateMachine::sharedTimeOverride(uint64_t machineFile,
                                                                             uint64_t stateHash) {
    if (!machineFile) return std::make_shared<TimeBlendOverride>();
    static std::mutex s_mutex;
    static std::map<std::pair<uint64_t, uint64_t>, std::shared_ptr<TimeBlendOverride>> s_cells;
    std::lock_guard<std::mutex> lock(s_mutex);
    auto& cell = s_cells[{machineFile, stateHash}];
    if (!cell) cell = std::make_shared<TimeBlendOverride>();
    return cell;
}

void AnimationStateMachine::setTimeBlendT(uint64_t stateHash, float value) {
    // Writes the definition's time-blend override, even when the state is not
    // current, and nothing ever resets it. Non-timeblend states ignore it.
    const auto it = m_states.find(stateHash);
    if (it == m_states.end() || it->second.kind != StateDef::Kind::TimeBlend || !it->second.timeOverride)
        return;
    it->second.timeOverride->value.store(value, std::memory_order_relaxed);
    m_dirty = true;
}

bool AnimationStateMachine::setSegmentParameter(uint64_t stateHash, uint64_t nameHash, float value) {
    ensureOwnLoaded();
    if (!stateHash || !m_states.contains(stateHash)) return false;   // unknown state -> no-op
    m_dirty = true;
    if (nameHash == Hash64::hashString("t", 0)) setTimeBlendT(stateHash, value);
    SegmentInstance* seg = segmentOfState(stateHash);
    if (!seg) return false;
    for (auto& entry : seg->overrides)
        if (entry.first == nameHash) {
            entry.second = value;   // never appends: only the state's own <param>s exist here
            return true;
        }
    return false;
}

bool AnimationStateMachine::setSegmentParameterSoft(uint64_t stateHash, uint64_t nameHash,
                                                    float value, float blend) {
    ensureOwnLoaded();
    if (!stateHash || !m_states.contains(stateHash)) return false;
    m_dirty = true;
    SegmentInstance* seg = segmentOfState(stateHash);
    if (!seg) return false;
    for (auto& entry : seg->overrides)
        if (entry.first == nameHash) {
            entry.second = (1.f - blend) * entry.second + blend * value;
            return true;
        }
    return false;
}

float AnimationStateMachine::getSegmentParameter(uint64_t stateHash, uint64_t nameHash) const {
    const SegmentInstance* seg = segmentOfState(stateHash);
    if (!seg) return 0.f;
    for (const auto& entry : seg->overrides)
        if (entry.first == nameHash) return entry.second;
    return 0.f;
}

void AnimationStateMachine::trigger(const std::string& name) {
    FlushOnReturn flushOnReturn{*this};
    for (const uint64_t seg : m_segmentOrder) {
        const auto sit = m_segments.find(seg);
        if (sit != m_segments.end() && sit->second.currentState)
            fireKeys(sit->second.currentState, AnimStateKey::At::Trigger, name);
    }
}

void AnimationStateMachine::stop() {
    FlushOnReturn flushOnReturn{*this};
    // Hard machine stop: every layer is destroyed at once (no fade). Lua stop() body is not
    // traced; this keeps the previous behaviour.
    for (auto& [segHash, seg] : m_segments) {
        if (seg.instance) { seg.instance->stop(); seg.instance.reset(); }
        for (auto& layer : seg.outgoing)
            if (layer.instance) layer.instance->stop();
        seg.outgoing.clear();
        seg.segFade = FadeRecord{};
        seg.fadeIn = FadeRecord::at(1.f);
        seg.currentState = 0;
        seg.exitFired = false;
    }
    m_hasStance = false;
}

void AnimationStateMachine::stopSegment(uint64_t segmentHash) {
    FlushOnReturn flushOnReturn{*this};
    const auto it = m_segments.find(segmentHash);
    if (it == m_segments.end()) return;
    // stop_segment = State::leave(seg, no target):
    // exit keys fire, then the layers and the segment fade out over the state's <default blend_out>.
    SegmentInstance& seg = it->second;
    const uint64_t state = seg.currentState;
    if (state && !seg.exitFired) fireKeys(state, AnimStateKey::At::Exit);
    const auto def = m_states.find(state);
    fadeOutSegment(seg, def != m_states.end() ? def->second.defaultBlendOut : 0.f);
    seg.currentState = 0;
    seg.exitFired = false;
    seg.finished = seg.finishedNoExit = false;
}

void AnimationStateMachine::update(float dt, bool evaluate) {
    if (!m_enabled) return;
    ++m_tick;
    m_inTick = true;
    // Modifier records tick with the state machine:
    // enable/disable changes requested since the last tick take effect now, and the one-shot blend
    // flag of every record is cleared.
    tickModifierRecords();
    struct TickScope {
        AnimationStateMachine& sm;
        ~TickScope() {
            sm.m_inTick = false;
            sm.m_dirty = false;   // cleared after the tick
            if (!sm.m_manualKeyFlush) sm.flushKeyEvents();
        }
    } tickScope{*this};

    // Tick step 2: natural exits flagged by the
    // PREVIOUS update are performed before any state advances. A segment whose state finished
    // without an <exit> is released only while a lower-index segment is busy.
    for (size_t i = 0; i < m_segmentOrder.size(); ++i) {
        SegmentInstance& seg = m_segments[m_segmentOrder[i]];
        if (seg.finished) {
            seg.finished = false;
            const uint64_t from = seg.currentState;
            const uint64_t target = seg.exitTarget;
            // Leave after a natural exit: the keys in
            // [current point, 1.0) are dispatched first (time AND trigger keys, authored order,
            // half-open window), then the exit keys.
            if (seg.instance) fireLeaveTailKeys(from, *seg.instance);
            seg.exitFired = true;
            fireKeys(from, AnimStateKey::At::Exit);
            if (seg.currentState == from && target) enterState(target);
        } else if (seg.finishedNoExit) {
            seg.finishedNoExit = false;
            bool lowerBusy = false;
            for (size_t j = 0; j < i; ++j) {
                const auto lower = m_segments.find(m_segmentOrder[j]);
                if (lower != m_segments.end() && lower->second.currentState) { lowerBusy = true; break; }
            }
            if (lowerBusy) releaseSegment(seg);
        }
    }

    for (const uint64_t segHash : m_segmentOrder) {
        SegmentInstance& seg = m_segments[segHash];
        // A state entered from inside this tick does not advance until the next one
        // (zero dt when the enter stamp equals the current frame).
        const float stateDt = seg.enterTick == m_tick ? 0.f : dt;
        // A full_blend callback is allowed to redirect this segment (fps/idle -> fps/empty).
        // Dispatch only after the prior update exposed a fully weighted pose to GameObject, matching
        // the source engine's queued-redirect ordering rather than treating full_blend as an enter key.
        if (seg.fullBlendReady) {
            const uint64_t state = seg.fullBlendState;
            seg.fullBlendReady = false;
            seg.fullBlendState = 0;
            if (state && seg.currentState == state)
                fireKeys(state, AnimStateKey::At::FullBlend);
        }
        if (seg.instance) {
            const uint64_t timedState = seg.currentState;
            const uint64_t timedGeneration = seg.generation;
            StateInstance* const advancedInstance = seg.instance.get();
            const TimedKeyTimeline before = seg.instance->timedKeyTimeline();
            // State speed is re-evaluated EVERY frame against the current variables unless set_speed
            // overrode it.
            if (!seg.speedOverridden && timedState)
                if (const auto sd = m_states.find(timedState); sd != m_states.end() && sd->second.speedProgram)
                    seg.instance->setSpeed(evalStateSpeed(sd->second, &seg));
            // MixState::update: only when the instance is dirty (a transition
            // or any setter this frame) write the segment's overrides and re-evaluate the member
            // weights. Speed was evaluated above, before the overrides are written.
            if (m_dirty) refreshSegment(seg);
            seg.instance->advance(stateDt);
            // Time in state: wall dt by default, or speed-scaled dt when opted in.
            seg.elapsed += m_behavior.stateClock == AnimationBehaviorOptions::StateClock::SpeedScaledDelta
                               ? stateDt * seg.instance->speed() : stateDt;
            const TimedKeyTimeline after = seg.instance->timedKeyTimeline();
            if (timedState && seg.currentState == timedState)
                fireCrossedTriggerKeysForSegment(segHash, timedState, *advancedInstance,
                                                 advancedInstance, timedGeneration, false);
            if (timedState && seg.currentState == timedState
                && seg.instance.get() == advancedInstance
                && seg.generation == timedGeneration)
                fireTimedKeys(segHash, timedState, timedGeneration,
                              before.traversal, after.traversal,
                              before.durationSeconds, before.looping);
        }
        // Natural end detection. The decision reads
        // the CURRENT state's own clock and only FLAGS the segment: the exit itself is performed at
        // the start of the next tick. A once state with an exit is flagged early, when
        // rel > 1 - speed*blend/length, so the exit crossfade completes exactly at the clip end.
        if (!seg.currentState || seg.exitFired || seg.finished || seg.finishedNoExit) continue;
        const auto it = m_states.find(seg.currentState);
        if (it == m_states.end()) { seg.exitFired = true; continue; }
        if (it->second.loop) continue;
        StateInstance* clock = seg.instance.get();
        if (!clock) continue;
        const float blend = seg.exitTarget ? exitBlendSeconds(seg.currentState, seg.exitTarget)
                                           : it->second.defaultBlendOut;
        const float length = std::max(clock->timedKeyTimeline().durationSeconds, 1e-4f);
        const bool reached = clock->activeFinished()
            || (blend > 0.f && clock->activeTimeFraction() > 1.f - clock->speed() * blend / length);
        if (!reached) continue;
        if (seg.exitTarget) seg.finished = true;
        else seg.finishedNoExit = true;
    }

    // Animator step: every layer's
    // fade-in record, then the segment record, advance by the animator dt; dead layers are removed.
    // LOD-skipped frames only carry the time.
    if (!evaluate) {
        m_carriedDt += dt;
        return;
    }
    const float animDt = dt + m_carriedDt;
    m_carriedDt = 0.f;
    for (const uint64_t segHash : m_segmentOrder) {
        SegmentInstance& seg = m_segments[segHash];
        // Left layers are plain controllers now: they advance with the animator dt
        // and no longer dispatch their state's keys — those come only from State::update.
        for (auto& layer : seg.outgoing) {
            layer.fadeIn.update(animDt);
            if (layer.instance) {
                layer.instance->advance(animDt);
                layer.instance->animatorStep(m_animatorRoot);
            }
        }
        if (seg.instance) {
            seg.fadeIn.update(animDt);
            seg.instance->animatorStep(m_animatorRoot);
        }
        pruneDeadLayers(seg);
        seg.segFade.update(animDt);
        // full_blend (the controller's fade-in current reaches
        // 1.0) is armed here and dispatched at the start of the next update.
        if (seg.fullBlendState && seg.fullBlendState == seg.currentState && seg.instance
            && seg.fadeIn.current >= 1.f && !seg.fullBlendReady)
            seg.fullBlendReady = true;
    }
    stepRootMotion();
    // The modifier pass follows the composite, root delta, driving and key flush; the
    // owner runs it through runModifierPass() with the dt of this evaluated step.
    m_modifierPassDt = animDt;
    m_modifierPassDue = true;
}

// DELTA root composite. Walks the
// segments top-down while remaining > 1e-4; a segment with sum(mixW) == 0 is skipped; inner =
// clamp(sum cw, 0, 1) with NO fade-in and NO segment fade; w = inner * remaining (skipped <= 1e-4).
// Position: acc += w * sum(cw * delta). Rotation: sign-aligned weighted sum (normal path); `remaining`
// drops only when the segment produced a rotation. The result is acc / (1 - remaining) added to the
// animator root, and the root group's output becomes the new animator root.
//
// With root_blending TRUE (the default) the root group instead runs the NORMAL
// (or TARGET, when its instant bit is set) composite: each controller's absolute sample times its
// offset matrix, weighted by fadeIn x mixW x groupWeight, the segment by segFade x clamp(sum, 0, 1),
// normalised, with the same top-down budget. The per-step realign makes every controller's sample
// "the animator root advanced by that clip's local step", so Root' = Root (+) sum(w d) / sum(w).
void AnimationStateMachine::stepRootMotion() {
    m_rootDelta = {};
    double remaining = 1.0;
    double ax = 0, ay = 0, az = 0;
    double rq[4] = {0, 0, 0, 0};
    bool anyRot = false;
    std::vector<RootControllerSample> ctrls;
    if (m_rootBlending) {
        const uint64_t rootHash = rootBoneHash();
        const bool target = rootHash && m_instantBones.contains(rootHash);
        double posW = 0.0;
        std::vector<RootControllerSample> layerCtrls;
        for (size_t si = m_segmentOrder.size(); si-- > 0;) {
            if (remaining <= 1e-4) break;
            const SegmentInstance& seg = m_segments.at(m_segmentOrder[si]);
            ctrls.clear();
            const auto gather = [&](const StateInstance* inst, const FadeRecord& fade) {
                if (!inst) return;
                layerCtrls.clear();
                inst->collectRootControllers(layerCtrls);
                const float f = target ? fade.target : fade.current;
                for (auto& c : layerCtrls) {   // fadeIn x mixW x groupWeight (x fadeOut = 1: no mute)
                    c.mixW *= f;
                    c.cw *= f;
                    ctrls.push_back(c);
                }
            };
            for (const auto& layer : seg.outgoing) gather(layer.instance.get(), layer.fadeIn);
            gather(seg.instance.get(), seg.fadeIn);
            double sumMixFade = 0.0, sumCw = 0.0;
            for (const auto& c : ctrls) { sumMixFade += c.mixW; sumCw += c.cw; }
            const float segFade = target ? seg.segFade.target : seg.segFade.current;
            if (sumMixFade == 0.0 || segFade == 0.f) continue;
            const double w = segFade * std::clamp(sumCw, 0.0, 1.0) * remaining;
            if (w <= 1e-4) continue;
            double sx = 0, sy = 0, sz = 0, wsum = 0;
            double segQ[4] = {0, 0, 0, 0};
            bool segOk = false;
            for (const auto& c : ctrls) {
                if (c.cw <= 1e-4f) continue;
                // A track missing one channel contributes "no change" to it (INFERRED: the original engine
                // always has both curves; the rest of the pose uses the bind value there).
                if (c.hasPos) { sx += c.cw * c.dx; sy += c.cw * c.dy; sz += c.cw * c.dz; }
                wsum += c.cw;
                const double rx = c.hasRot ? c.qx : m_animatorRoot.qx, ry = c.hasRot ? c.qy : m_animatorRoot.qy;
                const double rz = c.hasRot ? c.qz : m_animatorRoot.qz, rw = c.hasRot ? c.qw : m_animatorRoot.qw;
                // Sign alignment is per controller against the running sum, oldest layer first.
                const double dot = segQ[0] * rx + segQ[1] * ry + segQ[2] * rz + segQ[3] * rw;
                const double sgn = dot < 0.0 ? -1.0 : 1.0;
                segQ[0] += sgn * c.cw * rx; segQ[1] += sgn * c.cw * ry;
                segQ[2] += sgn * c.cw * rz; segQ[3] += sgn * c.cw * rw;
                segOk = true;
            }
            if (!segOk || wsum <= 0.0) continue;   // position and rotation succeed or fail together
            const double sl = std::sqrt(segQ[0]*segQ[0] + segQ[1]*segQ[1] + segQ[2]*segQ[2] + segQ[3]*segQ[3]);
            if (sl <= 1e-12) continue;
            for (double& v : segQ) v /= sl;
            // Position: running normalised average of the per-segment normalised mean.
            const double W = posW + w;
            ax = (ax * posW + (sx / wsum) * w) / W;
            ay = (ay * posW + (sy / wsum) * w) / W;
            az = (az * posW + (sz / wsum) * w) / W;
            posW = W;
            const double dot = rq[0] * segQ[0] + rq[1] * segQ[1] + rq[2] * segQ[2] + rq[3] * segQ[3];
            const double sgn = dot < 0.0 ? -1.0 : 1.0;
            for (int k = 0; k < 4; ++k) rq[k] += sgn * w * segQ[k];
            remaining -= w;
            anyRot = true;
        }
    } else
    for (size_t si = m_segmentOrder.size(); si-- > 0;) {
        if (remaining <= 1e-4) break;
        const SegmentInstance& seg = m_segments.at(m_segmentOrder[si]);
        ctrls.clear();
        for (const auto& layer : seg.outgoing)
            if (layer.instance) layer.instance->collectRootControllers(ctrls);
        if (seg.instance) seg.instance->collectRootControllers(ctrls);
        double sumMixW = 0.0, sumCw = 0.0;
        for (const auto& c : ctrls) { sumMixW += c.mixW; sumCw += c.cw; }
        if (sumMixW == 0.0) continue;
        const double inner = std::clamp(sumCw, 0.0, 1.0);
        const double w = inner * remaining;
        if (w <= 1e-4) continue;
        double sx = 0, sy = 0, sz = 0;
        double segQ[4] = {0, 0, 0, 0};
        bool segRot = false;
        for (const auto& c : ctrls) {
            if (c.cw <= 1e-4f) continue;
            if (c.hasPos) { sx += c.cw * c.dx; sy += c.cw * c.dy; sz += c.cw * c.dz; }
            if (c.hasRot) {
                const double dot = segQ[0] * c.qx + segQ[1] * c.qy + segQ[2] * c.qz + segQ[3] * c.qw;
                const double sgn = dot < 0.0 ? -1.0 : 1.0;
                segQ[0] += sgn * c.cw * c.qx; segQ[1] += sgn * c.cw * c.qy;
                segQ[2] += sgn * c.cw * c.qz; segQ[3] += sgn * c.cw * c.qw;
                segRot = true;
            }
        }
        ax += w * sx; ay += w * sy; az += w * sz;
        if (!segRot) continue;
        const double sl = std::sqrt(segQ[0]*segQ[0] + segQ[1]*segQ[1] + segQ[2]*segQ[2] + segQ[3]*segQ[3]);
        if (sl <= 1e-12) continue;
        for (double& v : segQ) v /= sl;
        const double dot = rq[0] * segQ[0] + rq[1] * segQ[1] + rq[2] * segQ[2] + rq[3] * segQ[3];
        const double sgn = dot < 0.0 ? -1.0 : 1.0;
        for (int k = 0; k < 4; ++k) rq[k] += sgn * w * segQ[k];
        remaining -= w;
        anyRot = true;
    }
    if (!m_rootBlending && remaining < 1.0) {
        const double inv = 1.0 / (1.0 - remaining);
        ax *= inv; ay *= inv; az *= inv;
    }
    // End-of-step realign: every controller's Offset is
    // recomputed against the animator root as it stands after this step. The wrap (A * Offset) was
    // applied earlier in the step and stays layered on top for the next one.
    const auto realignAll = [this] {
        for (const uint64_t segHash : m_segmentOrder) {
            SegmentInstance& seg = m_segments[segHash];
            for (auto& layer : seg.outgoing)
                if (layer.instance) layer.instance->realignControllers(m_animatorRoot);
            if (seg.instance) seg.instance->realignControllers(m_animatorRoot);
        }
    };
    if (!anyRot) { realignAll(); return; }   // flagged group with no result keeps the animator root
    const double rl = std::sqrt(rq[0]*rq[0] + rq[1]*rq[1] + rq[2]*rq[2] + rq[3]*rq[3]);
    double nq[4] = {0, 0, 0, 1};
    if (rl > 1e-12) for (int k = 0; k < 4; ++k) nq[k] = rq[k] / rl;
    const RigidXf before = m_animatorRoot;
    m_animatorRoot = RigidXf::make(nq[0], nq[1], nq[2], nq[3],
                                   before.px + ax, before.py + ay, before.pz + az);
    m_rootValid = true;
    realignAll();
    // The delta is reported in the body frame: the animator root carries the accumulated yaw, so
    // acc is rotated by conj(rootBefore.rot); the consumer applies the unit rotation once (world delta).
    {
        double bx, by, bz;
        RigidXf::make(-before.qx, -before.qy, -before.qz, before.qw, 0, 0, 0).rotate(ax, ay, az, bx, by, bz);
        ax = bx; ay = by; az = bz;
    }
    // dRot = conj(before) * after.
    const double bc[4] = {-before.qx, -before.qy, -before.qz, before.qw};
    const double aq[4] = {nq[0], nq[1], nq[2], nq[3]};
    double dq[4];
    RigidXf::qmul(bc, aq, dq);
    m_rootDelta.valid = true;
    m_rootDelta.dx = ax; m_rootDelta.dy = ay; m_rootDelta.dz = az;
    m_rootDelta.qx = dq[0]; m_rootDelta.qy = dq[1]; m_rootDelta.qz = dq[2]; m_rootDelta.qw = dq[3];
}

void AnimationStateMachine::evaluateSegment(const SegmentInstance& seg, PoseFrame& out) const {
    out.bones.clear();
    out.rotParts.clear();
    out.root = {};
    struct LayerView { const StateInstance* instance; const FadeRecord* fade; };
    std::vector<LayerView> layers;
    layers.reserve(seg.outgoing.size() + 1);
    for (const auto& layer : seg.outgoing)
        if (layer.instance) layers.push_back({layer.instance.get(), &layer.fadeIn});
    if (seg.instance) layers.push_back({seg.instance.get(), &seg.fadeIn});
    if (layers.empty()) return;

    // Fast path: one settled layer in a settled segment is exactly its own pose.
    if (layers.size() == 1 && !seg.fadeIn.active() && seg.fadeIn.current == 1.f
        && !seg.segFade.active() && seg.segFade.current == 1.f && m_instantBones.empty()) {
        layers.front().instance->evaluate(out);
        return;
    }

    // Segment weight and sample: every controller
    // contributes w = fadeIn x mixW x mask; the segment pose is the average over ALL of them and the
    // segment's coverage is segFade x clamp(sum w, 0, 1). A layer reports its members' raw sums
    // (BlendedBonePose::posWeight/rotWeight/rotSumLen), so the joint average is exact for positions;
    // rotations are sign-aligned per controller (RotPart) when the producer reports them.
    struct Acc {
        double inner = 0.0;
        double px = 0.0, py = 0.0, pz = 0.0, pw = 0.0;
        double qx = 0.0, qy = 0.0, qz = 0.0, qw = 0.0;
        bool hasRot = false;
    };
    std::unordered_map<uint64_t, Acc> acc;
    std::vector<uint64_t> order;
    size_t rootLayer = 0;
    float rootFade = -1.f;
    std::vector<PoseFrame> frames(layers.size());
    for (size_t li = 0; li < layers.size(); ++li) {
        layers[li].instance->evaluate(frames[li]);
        // Controller root: taken from the most weighted layer (ties: the newer one). The root
        // group runs through the DELTA path (stepRootMotion); evaluateFrame ignores this layer root.
        if (layers[li].fade->current >= rootFade) { rootFade = layers[li].fade->current; rootLayer = li; }
        for (const auto& p : frames[li].bones) {
            const float f = m_instantBones.contains(p.boneNameHash) ? layers[li].fade->target
                                                                     : layers[li].fade->current;
            if (f <= 0.f) continue;
            const double posW = p.posWeight > 0.f ? p.posWeight : p.coverage;
            const double rotW = p.rotWeight > 0.f ? p.rotWeight : p.coverage;
            const double rotLen = p.rotSumLen > 0.f ? p.rotSumLen : rotW;
            auto [slot, inserted] = acc.try_emplace(p.boneNameHash);
            if (inserted) order.push_back(p.boneNameHash);
            Acc& a = slot->second;
            a.inner += f * std::max(posW, rotW);
            if (p.hasPos && posW > 0.0) {
                const double w = f * posW;
                a.px += w * p.px; a.py += w * p.py; a.pz += w * p.pz; a.pw += w;
            }
            if (p.hasRot && p.rotPartCount > 0 && p.rotPartBegin + p.rotPartCount <= frames[li].rotParts.size()) {
                // EVERY controller is sign-aligned individually against
                // the running sum, in controller order (outgoing layers first, oldest first).
                for (uint32_t k = 0; k < p.rotPartCount; ++k) {
                    const RotPart& rp = frames[li].rotParts[p.rotPartBegin + k];
                    const double w = f * rp.w;
                    const double dot = a.qx * rp.qx + a.qy * rp.qy + a.qz * rp.qz + a.qw * rp.qw;
                    const double sgn = dot < 0.0 ? -1.0 : 1.0;
                    a.qx += sgn * w * rp.qx; a.qy += sgn * w * rp.qy;
                    a.qz += sgn * w * rp.qz; a.qw += sgn * w * rp.qw;
                    a.hasRot = true;
                }
            } else if (p.hasRot && rotLen > 0.0) {
                // Fallback for producers that report no per-controller parts: per-layer alignment.
                const double w = f * rotLen;
                const double dot = a.qx * p.qx + a.qy * p.qy + a.qz * p.qz + a.qw * p.qw;
                const double sgn = dot < 0.0 ? -1.0 : 1.0;
                a.qx += sgn * w * p.qx; a.qy += sgn * w * p.qy;
                a.qz += sgn * w * p.qz; a.qw += sgn * w * p.qw;
                a.hasRot = true;
            }
        }
    }
    out.root = frames[rootLayer].root;
    out.bones.reserve(order.size());
    for (const uint64_t bone : order) {
        const Acc& a = acc[bone];
        const float segF = m_instantBones.contains(bone) ? seg.segFade.target : seg.segFade.current;
        BlendedBonePose p;
        p.boneNameHash = bone;
        if (a.pw > 0.0) {
            p.hasPos = true;
            p.px = static_cast<float>(a.px / a.pw);
            p.py = static_cast<float>(a.py / a.pw);
            p.pz = static_cast<float>(a.pz / a.pw);
        }
        if (a.hasRot) {
            const double len = std::sqrt(a.qx * a.qx + a.qy * a.qy + a.qz * a.qz + a.qw * a.qw);
            if (len > 0.0) {
                p.hasRot = true;
                p.qx = static_cast<float>(a.qx / len); p.qy = static_cast<float>(a.qy / len);
                p.qz = static_cast<float>(a.qz / len); p.qw = static_cast<float>(a.qw / len);
            }
        }
        if (!p.hasPos && !p.hasRot) continue;
        p.coverage = segF * std::clamp(static_cast<float>(a.inner), 0.f, 1.f);
        out.bones.push_back(p);
    }
}

void AnimationStateMachine::evaluateFrame(PoseFrame& out) const {
    compositeBones(out);
    // Root: the DELTA path animator root, not an absolute clip sample. Segment/layer
    // root samples carried by StateInstance::evaluate are ignored here.
    out.root = {};
    if (m_rootDelta.valid) {   // only a step that produced a root result reports one (else unchanged)
        out.root.hasPosition = out.root.hasRotation = true;
        out.root.px = static_cast<float>(m_animatorRoot.px);
        out.root.py = static_cast<float>(m_animatorRoot.py);
        out.root.pz = static_cast<float>(m_animatorRoot.pz);
        out.root.qx = static_cast<float>(m_animatorRoot.qx);
        out.root.qy = static_cast<float>(m_animatorRoot.qy);
        out.root.qz = static_cast<float>(m_animatorRoot.qz);
        out.root.qw = static_cast<float>(m_animatorRoot.qw);
    }
    out.rootDelta = m_rootDelta;
}

void AnimationStateMachine::compositeBones(PoseFrame& out) const {
    out.bones.clear();
    out.rotParts.clear();
    out.root = {};
    if (m_segmentOrder.empty()) return;
    if (m_segmentOrder.size() == 1) {
        // A lone segment has nothing to blend toward — emit as-is (matches the source normalise-up).
        evaluateSegment(m_segments.at(m_segmentOrder.front()), out);
        return;
    }
    // Segment composite, per bone:
    // segments are visited TOP-DOWN (highest index = last in m_segmentOrder first) with a remaining
    // budget r = 1; a segment contributes w = coverage * r (skipped when w <= 1e-4), where coverage
    // already includes the segment fade and the layer fades (evaluateSegment); positions are a
    // running normalised average, rotations a sign-aligned weighted sum normalised at the end; the
    // walk stops once r <= 1e-4. A fully covering segment therefore hides everything below it, and a
    // partial one blends the lower segments through in proportion to the budget it leaves.
    // Known gap: channels are accumulated independently (the original engine requires both samples
    // of a segment).
    std::vector<PoseFrame> frames(m_segmentOrder.size());
    for (size_t i = 0; i < m_segmentOrder.size(); ++i) {
        evaluateSegment(m_segments.at(m_segmentOrder[i]), frames[i]);
        // Root sample: per-channel last-wins over m_segmentOrder (the controller root is never a
        // partial assert; the real root comes from stepRootMotion and replaces it in evaluateFrame).
        const PoseFrame& segFrame = frames[i];
        if (segFrame.root.hasPosition) {
            out.root.hasPosition = true;
            out.root.px = segFrame.root.px;
            out.root.py = segFrame.root.py;
            out.root.pz = segFrame.root.pz;
        }
        if (segFrame.root.hasRotation) {
            out.root.hasRotation = true;
            out.root.qx = segFrame.root.qx;
            out.root.qy = segFrame.root.qy;
            out.root.qz = segFrame.root.qz;
            out.root.qw = segFrame.root.qw;
        }
    }
    struct Acc {
        float remaining = 1.f;
        double posWeight = 0.0;
        double px = 0.0, py = 0.0, pz = 0.0;
        double qx = 0.0, qy = 0.0, qz = 0.0, qw = 0.0;
        bool hasRot = false;
    };
    std::unordered_map<uint64_t, Acc> acc;
    for (size_t i = m_segmentOrder.size(); i-- > 0;) {
        for (const auto& p : frames[i].bones) {
            Acc& a = acc[p.boneNameHash];
            if (a.remaining <= 1e-4f) continue;
            const float w = std::clamp(p.coverage, 0.f, 1.f) * a.remaining;
            if (w <= 1e-4f || (!p.hasPos && !p.hasRot)) continue;
            if (p.hasPos) {
                const double W = a.posWeight + w;
                a.px = (a.px * a.posWeight + p.px * w) / W;
                a.py = (a.py * a.posWeight + p.py * w) / W;
                a.pz = (a.pz * a.posWeight + p.pz * w) / W;
                a.posWeight = W;
            }
            if (p.hasRot) {
                const double dot = a.qx * p.qx + a.qy * p.qy + a.qz * p.qz + a.qw * p.qw;
                const double sgn = dot < 0.0 ? -1.0 : 1.0;
                a.qx += sgn * w * p.qx; a.qy += sgn * w * p.qy;
                a.qz += sgn * w * p.qz; a.qw += sgn * w * p.qw;
                a.hasRot = true;
            }
            a.remaining -= w;
        }
    }
    out.bones.reserve(acc.size());
    for (const auto& [bone, a] : acc) {
        if (a.posWeight <= 0.0 && !a.hasRot) continue;
        BlendedBonePose p;
        p.boneNameHash = bone;
        if (a.posWeight > 0.0) {
            p.hasPos = true;
            p.px = static_cast<float>(a.px); p.py = static_cast<float>(a.py); p.pz = static_cast<float>(a.pz);
        }
        if (a.hasRot) {
            const double len = std::sqrt(a.qx * a.qx + a.qy * a.qy + a.qz * a.qz + a.qw * a.qw);
            p.hasRot = true;
            if (len > 0.0) {
                p.qx = static_cast<float>(a.qx / len); p.qy = static_cast<float>(a.qy / len);
                p.qz = static_cast<float>(a.qz / len); p.qw = static_cast<float>(a.qw / len);
            }
        }
        p.coverage = std::clamp(1.f - a.remaining, 0.f, 1.f);
        out.bones.push_back(p);
    }
}

void AnimationStateMachine::evaluate(std::vector<BlendedBonePose>& out) const {
    // Legacy flat-vector wrapper over evaluateFrame (appends root_point) — kept until callers
    // move to PoseFrame.
    PoseFrame f;
    evaluateFrame(f);
    out = std::move(f.bones);
    if (f.root.hasPosition || f.root.hasRotation) {
        BlendedBonePose rp{};
        rp.boneNameHash = rootBoneHash() ? rootBoneHash() : rootPointHash();
        rp.hasPos = f.root.hasPosition;
        rp.hasRot = f.root.hasRotation;
        rp.px = f.root.px; rp.py = f.root.py; rp.pz = f.root.pz;
        rp.qx = f.root.qx; rp.qy = f.root.qy; rp.qz = f.root.qz; rp.qw = f.root.qw;
        rp.coverage = 1.f;
        out.push_back(rp);
    }
}

bool AnimationStateMachine::active() const {
    for (const auto& [segHash, seg] : m_segments) {
        if (seg.instance && seg.instance->active()) return true;
        for (const auto& layer : seg.outgoing)
            if (layer.instance && layer.instance->active()) return true;
    }
    return false;
}

bool AnimationStateMachine::isClipPlaying(uint64_t pathHash) const {
    // A fading-out layer still plays its clips until it is removed (its controllers exist).
    for (const auto& [segHash, seg] : m_segments) {
        if (seg.instance && seg.instance->isClipPlaying(pathHash)) return true;
        for (const auto& layer : seg.outgoing)
            if (layer.instance && layer.instance->isClipPlaying(pathHash)) return true;
    }
    return false;
}

bool AnimationStateMachine::inState() const {
    for (const auto& [segHash, seg] : m_segments)
        if (seg.currentState) return true;
    return false;
}

std::vector<AnimationStateMachine::ActiveSegmentSnapshot> AnimationStateMachine::activeSegments() const {
    std::vector<ActiveSegmentSnapshot> result;
    result.reserve(m_segmentOrder.size());
    for (const uint64_t segHash : m_segmentOrder) {
        const auto segIt = m_segments.find(segHash);
        if (segIt == m_segments.end() || segIt->second.currentState == 0)
            continue;
        const SegmentInstance& seg = segIt->second;
        ActiveSegmentSnapshot snap;
        snap.segmentHash = segHash;
        snap.stateHash = seg.currentState;
        snap.elapsed = seg.elapsed;
        if (const auto stIt = m_states.find(seg.currentState); stIt != m_states.end()) {
            snap.stateName = stIt->second.name;
            snap.looping = stIt->second.loop;
            snap.speed = seg.instance ? seg.instance->speed() : evalStateSpeed(stIt->second, &seg);
        } else if (seg.instance) {
            snap.speed = seg.instance->speed();
        }
        result.push_back(std::move(snap));
    }
    return result;
}

std::vector<std::pair<uint64_t, float>> AnimationStateMachine::globalVariables() const {
    std::vector<std::pair<uint64_t, float>> result(m_globals.begin(), m_globals.end());
    std::sort(result.begin(), result.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    return result;
}

std::vector<uint64_t> AnimationStateMachine::availableRedirects() const {
    std::vector<uint64_t> result;
    std::unordered_set<uint64_t> seen;
    auto addFromState = [&](uint64_t stateHash) {
        const auto it = m_states.find(stateHash);
        if (it == m_states.end()) return;
        for (const auto& [redirectHash, alts] : it->second.transitions) {
            if (!alts.empty() && seen.insert(redirectHash).second)
                result.push_back(redirectHash);
        }
    };
    ensureTemplateChains();
    for (const uint64_t segHash : m_segmentOrder) {
        const auto segIt = m_segments.find(segHash);
        if (segIt == m_segments.end() || segIt->second.currentState == 0)
            continue;
        const uint64_t cur = segIt->second.currentState;
        addFromState(cur);
        if (const auto tc = m_templateChains.find(cur); tc != m_templateChains.end()) {
            for (const uint64_t tmpl : tc->second)
                addFromState(tmpl);
        }
    }
    if (m_machineTemplate != 0)
        addFromState(m_machineTemplate);
    for (const auto& [redirectHash, target] : m_redirectToState) {
        if (target != 0 && seen.insert(redirectHash).second)
            result.push_back(redirectHash);
    }
    return result;
}

} // namespace render
