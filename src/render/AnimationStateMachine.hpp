#ifndef PETROLENGINE_ANIMATIONSTATEMACHINE_HPP
#define PETROLENGINE_ANIMATIONSTATEMACHINE_HPP

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Animation.hpp"
#include "AnimationOptions.hpp"
#include "FadeRecord.hpp"
#include "Modifier.hpp"
#include "StateInstance.hpp"
#include "animation/AnimationAssetSource.hpp"
#include "animation/AnimationAssets.hpp"

namespace render {

// Typed key notification emitted when an authored state key fires. Callback events describe a
// method invocation on a named target/class; Extension events describe a named key/value
// assignment for the runtime layer's extension state. src/render has no scripting access, so the
// runtime layer installs a handler and translates these events into its concrete object/extension
// calls.
struct AnimKeyEvent {
    enum class Kind { Callback, Extension };
    Kind kind = Kind::Callback;
    // Callback event payload.
    std::string className, callback, param1, param2, param3;
    // Extension event payload.
    std::string extensionKey, extensionValue;
};

// One authored key of a state's key set. Gameplay hooks are driven from these:
//   <key at="enter"   callback="spawn_mask"  class_name="base"/>
//   <key at="exit"    callback="anim_clbk_play_weapon_anim" class_name="base" param1="equip"/>
//   <key at="trigger" trigger="link" callback="relink_mask" class_name="base"/>
struct AnimStateKey {
    enum class At { Enter, Exit, Trigger, Loop, FullBlend, Time };
    enum class Timebase { Seconds, Frames, Relative };
    At at = At::Enter;
    Timebase timebase = Timebase::Seconds;
    float time = 0.f;        // numeric at="..." key, interpreted using timebase
    std::string callback;    // method to call on the extension
    std::string className;   // <key class_name=..>; always "base" in the shipped data
    std::string param1, param2, param3;
    std::string trigger;     // only for At::Trigger
    // Extension assignment key: an independent kind of key with no callback that records a
    // named flag/key-value pair in this machine's extension map (see hasExtension) and emits an
    // Extension event. The extension target and its value encoding are owned by the runtime layer.
    std::string extensionKey, extensionValue;
};

// One <state name=> record, private to the owning AnimationStateMachine instance (see the
// "per-instance, not shared" note below).
struct StateDef {
    std::string name;
    bool loop = false;
    uint64_t animName = 0;
    uint64_t exitState = 0;
    // Every <exit name=".." weight="..">, in document order (weight default 1). exitState mirrors
    // exits.front().first for the single-exit fast path and the template-chain walk; when there is
    // more than one, pickExitState picks by weighted random at exit time (authored data may
    // declare several <exit> alternatives on some one-shot states).
    std::vector<std::pair<uint64_t, float>> exits;
    // <state speed="N">: playback-rate multiplier for this state's normalized advance (authored
    // per-state speed, distinct from the runtime get_speed/set_speed override). Default 1.
    float speed = 1.f;
    // Compiled `speed` expression (re-evaluated EVERY frame against the current variables unless
    // set_speed overrode it). Null when absent or constant (`speed` then holds the value). `speed` is
    // the value at parse / for constant programs.
    std::shared_ptr<const AnimExpression> speedProgram;
    // <state segment="upper_body">: which independent playback layer this state belongs to (hash of
    // the attribute, or the hash of "base" when absent — the implicit default segment). A
    // machine plays several segments AT ONCE (cop_machine declares base/upper_body/upper_body_ext) —
    // e.g. "civilian/still/cover" (legs/body, segment=base) and "upper_body/equip" (arms, segment=
    // upper_body) are simultaneous, not a sequence. Confirmed at runtime: play_redirect("equip") and
    // play_redirect("idle") for the SAME unit resolve to states in different segments moments apart —
    // treating them as one current state let the later one silently stomp the earlier.
    uint64_t segment = 0;
    struct StateAnim {
        uint64_t name = 0;
        uint64_t weight = 0;
        // Authored weights allow arithmetic expressions, e.g. `cbt * (1-female)`.
        // Keep the source text: the hash alone cannot distinguish an expression from a global name.
        std::string weightExpression;
        // The same text compiled at parse against the names registered so far (null when empty).
        std::shared_ptr<const AnimExpression> weightProgram;
        // From the <anim blend_set=".."> metadata. `excludesRoot` (blend_set carries "no_root")
        // strips root_point from the blended pose; `fullBodyRoot` (blend_set == "all") marks a
        // full-body clip that DOES author root motion — the AnimationController latches this to
        // retain a civilian's completed root sample across a following all_no_root loop.
        bool excludesRoot = false;
        bool fullBodyRoot = false;
        uint64_t blendSet = 0;   // hash of the <anim blend_set=".."> name (0 = none on the state)
        // <anim time="N">: pin this member to a fixed sample time (seconds) instead of following the
        // state's normalized phase — static-pose members. Unset = phase-driven.
        std::optional<float> fixedTime;
        // type="timeblend" only: `<anim time>` compiled as an expression (a fraction of the clip,
        // default "0" -> null). fixedTime stays unset for these members.
        std::shared_ptr<const AnimExpression> timeProgram;
        // <anim state_length_contrib="false">: exclude this member's length from the state's
        // weight-blended duration (a short additive accent must not shorten the base loop).
        bool contributesToLength = true;
    };
    std::vector<StateAnim> anims;
    std::vector<AnimStateKey> keys;
    std::vector<std::pair<uint64_t, float>> paramDefaults;
    // <block name="X"/> children: while this state is a segment's current state, a redirect whose
    // NAME hashes to X (same namespace as <to name=>) is suppressed — playRedirect returns without
    // entering. Authored data uses these to pin a state through an animation window (reload,
    // equip) that would otherwise be interrupted by a stance/idle redirect.
    std::vector<uint64_t> blocks;
    // <to name=N redirect=R weight=W>: every <to> for the same N is an ALTERNATIVE (document
    // order); one is picked per resolution by weighted random over the evaluated weights.
    // A <to> without weight counts 1.
    struct TransitionAlt {
        uint64_t target = 0;
        std::string weightExpr;   // empty = constant weight 1
        std::shared_ptr<const AnimExpression> weightProgram;   // compiled at parse (see StateAnim)
    };
    std::unordered_map<uint64_t, std::vector<TransitionAlt>> transitions;
    // Per-transition crossfade times, from this state's <from>/<from_group> children. Values are
    // SECONDS (the XML `blend` is a frame count -> divided by kAuthoredFramesPerSecond at parse
    // time). `exact` is keyed
    // by the previous state's name hash; `groups` holds {path-prefix-hash, seconds} from
    // <from_group name="P" blend="N"> — a match on the LONGEST '/'-delimited prefix of the previous
    // state's name wins, and an `exact` entry beats any group. enterState wires it in.
    struct BlendFrom {
        std::unordered_map<uint64_t, float> exact;
        std::vector<std::pair<uint64_t, float>> groups;
    };
    BlendFrom blendFrom;
    bool isTemplate = false;   // <state type="template_state"> — abstract, inherited by path-prefix descendants
    // State subclass selected by <state type>:
    // once/loop -> SingleState (ONE <anim> picked at enter), mix/mixloop -> MixState, ...
    enum class Kind { Single, Mix, Empty, TimeBlend, Snapshot, Template, Unknown };
    Kind kind = Kind::Single;
    // <default blend_out=".."> in seconds: early-finish window of a once state with no <exit>.
    // 0 when not authored.
    float defaultBlendOut = 0.f;
    // <default blend=".."> in seconds: the root of the from-group tree, i.e. the blend-in used when no
    // <from>/<from_group> matches the previous state (the tree root = default).
    // 0 when not authored. hasDefaultBlend keeps an explicit
    // <default blend="0"> distinct from an absent one: absent inherits the template parent's
    // default (e.g. civilian template <default blend="7"/>), explicit 0 overrides it with a hard cut.
    float defaultBlend = 0.f;
    bool hasDefaultBlend = false;
    // type="timeblend": the state's fixed length in seconds (`length` x timebase, default one year)
    // and the `t` override cell (-1 = none). The cell is SHARED by every machine instance of the
    // same definition (see AnimationStateMachine::sharedTimeOverride).
    float fixedLength = 31536000.f;
    std::shared_ptr<TimeBlendOverride> timeOverride;
};

// play_raw parameters: the only table keys the original reads are `type`, `blend_set` and `t`.
struct RawStateParams {
    std::string type;        // exactly "once" / "loop" -> SingleState; anything else (incl. none) -> TimeBlend
    uint64_t blendSet = 0;   // `blend_set` hash (0 = none); applied only when the clip record is created
    float t = 0.f;           // `t` (TimeBlend only): initial value of the machine variable/param t
};

// Per-owner animation state machine (the "config" property is a plain per-INSTANCE field, not a
// shared lookup):
//   * playRedirect(name) -> transition -> STATE: fire its enter keys, play its clip, and when a
//     non-looping clip finishes fire the exit keys and hand over to the state named by <exit>.
//   * setParameter(pose) -> a mixloop blend weight (e.g. "husk_rifle1" -> "ntl_idle_rifle1").
//   * playPath(name)     -> a subset/anim name (or direct path) -> clip.
//
// State/redirect/param registries are OWNED BY THIS INSTANCE, loaded from exactly the files this
// unit's own rig declares — never a shared, scanned-from-every-loaded-bundle pool. The owning
// rig's state-machine reference names ONE specific state-machine asset, and THAT asset explicitly
// lists its own closed set of `<states file=..>` entries plus a `<default state=..>`.
// A prior version of this class scanned and registered EVERY state-machine asset in every loaded
// bundle into one process-wide static pool keyed by bare name, then tried to patch the resulting
// collisions (dozens of unrelated rigs reuse names like "std/idle") with a "sticky scope learned
// on first commit" heuristic. That could only ever get the FIRST lookup right by accident and
// still let unrelated rigs' states leak in for any name the unit's own files didn't define —
// which is why bots kept landing on foreign poses no matter how the heuristic was tuned. Loading
// only the declared closed set makes that structurally impossible: a name simply isn't found if
// this rig doesn't declare it.
//
// Only concrete resource caches (path hash -> parsed data) stay process-wide static. Subset aliases
// and their blend metadata belong to this instance because unrelated rigs may reuse a bare name.
class AnimationStateMachine {
public:
    using ResourceReadFn = std::function<std::optional<std::vector<uint8_t>>(
        uint64_t, animation::AnimationAssetKind)>;

    // The frame rate authored animation content uses (timebase="frames"): a <from>/<from_group>
    // `blend="N"` is N frames, which the parser divides by this to store the window in SECONDS.
    // This is an authored-data unit, NOT a simulation tick rate — playback advances by real frame
    // dt and is framerate-independent.
    static constexpr float kAuthoredFramesPerSecond =
        animation::kAuthoredFramesPerSecond;

    // Dispatch for typed <key> events. src/render deliberately has no scripting access, so the
    // runtime layer installs this handler and translates Callback events into its concrete object
    // method calls and Extension events into its named extension state.
    using KeyEventFn = std::function<void(const AnimKeyEvent&)>;
    void setKeyEventHandler(KeyEventFn fn) { m_keyEventCb = std::move(fn); }
    // Callback-only compatibility adapter over the typed event stream; Extension events are
    // delivered only through setKeyEventHandler.
    using KeyCallbackFn = std::function<void(const std::string& className,
                                             const std::string& callback,
                                             const std::string& param1,
                                             const std::string& param2,
                                             const std::string& param3)>;
    void setKeyCallback(KeyCallbackFn fn) {
        if (!fn) {
            m_keyEventCb = nullptr;
            return;
        }
        m_keyEventCb = [fn = std::move(fn)](const AnimKeyEvent& ev) {
            if (ev.kind == AnimKeyEvent::Kind::Callback)
                fn(ev.className, ev.callback, ev.param1, ev.param2, ev.param3);
        };
    }
    // Key events are QUEUED and dispatched later: after a scripting-initiated transition returns,
    // and in the owner's update after animator evaluation + root motion, before modifiers/IK.
    // Every public entry point (playRedirect/playState/trigger/stop/stopSegment) flushes on return.
    // update() also flushes on return unless the owner opts into manual flushing (GameObject does,
    // so it can flush at the original position). Internal extension flags are still updated
    // immediately.
    void setManualKeyFlush(bool manual) { m_manualKeyFlush = manual; }
    void flushKeyEvents();
    void flushKeyCallbacks() { flushKeyEvents(); }
    [[nodiscard]] size_t pendingKeyEventsForTest() const { return m_keyQueue.size(); }
    [[nodiscard]] size_t pendingKeyCallbacksForTest() const { return pendingKeyEventsForTest(); }
    // Names this instance's OWN state-machine asset (path hash), resolved from the owning
    // unit/object's animation-state-machine reference — see Scene::spawnUnit. Must be called
    // before the first playRedirect/triggerTransition/setParameter/etc; those lazily parse exactly
    // this file (and the `<states file=..>` it declares) into this instance's own registries on
    // first use. Without a scope, the instance has no states/redirects/params at all (bare
    // playPath still works).
    void setMachineAsset(uint64_t fileHash) { m_machineFile = fileHash; }
    void setFileScope(uint64_t fileHash) { setMachineAsset(fileHash); }
    // The owning object's animation definition asset (path hash). Its matching `<animation_set>`
    // lists the subset files that resolve authored clip names; blend-set names such as `all` are
    // also local to this asset.
    void setDefinitionAsset(uint64_t fileHash) {
        if (m_definitionAsset != fileHash) m_definitionSubsetsKnown = false;
        m_definitionAsset = fileHash;
    }
    void setAnimationDefScope(uint64_t fileHash) { setDefinitionAsset(fileHash); }
    // Debug-only: did setMachineAsset ever get a resource that actually exists (Scene::spawnUnit only
    // calls it after confirming the file is readable)? Distinguishes "this unit has no rig at all"
    // from "has a rig but nothing is playing".
    [[nodiscard]] bool hasRig() const { return m_machineFile != 0; }

    // ---- per-owner playback ----
    // transition/redirect -> state (or bare clip). Returns the hash of the state that was entered,
    // which the scripting layer hands back to its callers as an Idstring: the source scripting API
    // returns the entered STATE NAME, and callers pass that value straight back in as
    // setParameter's first argument. 0 = nothing resolved.
    uint64_t playRedirect(uint64_t redirectHash, float startSeconds = 0.f);
    // Neutral adapter name for playRedirect: trigger the transition registered for `transitionHash`.
    uint64_t triggerTransition(uint64_t transitionHash, float startSeconds = 0.f) {
        return playRedirect(transitionHash, startSeconds);
    }
    // playState(name): enter the named <state> directly (no redirect resolution). Compatibility
    // wrappers expect the entered STATE NAME (empty Idstring on failure) and guard on it; this
    // method returns the resolved current-state hash of the entered state's segment, 0 on failure.
    uint64_t playState(uint64_t stateHash, float startSeconds = 0.f);
    // Neutral adapter name for playState: enter a state directly by name hash.
    uint64_t enterNamedState(uint64_t stateHash, float startSeconds = 0.f) {
        return playState(stateHash, startSeconds);
    }
    float playPath(uint64_t pathHash, bool loop, float startSeconds = 0.f); // direct .animation path hash; returns duration
    void setParameter(const std::string& pose, uint64_t poseHash); // mixloop pose weight (menu poses)

    // ---- Runtime-created states: playRaw ----
    // Creates a NEW state named after its clip on every call (no cache), registers it on the machine
    // definition (see sharedRawStates: replaces an authored/previous state of the same name, name
    // list appended again), then enters it through the play path with delay 0: the current state of
    // EVERY segment is left, the raw state becomes segment `base`'s current state and snaps in.
    // Returns the state name hash, 0 when the machine is disabled or the enter fails (Idstring("")).
    // `displayName` is only the readable name (Idstring callers pass none).
    uint64_t playRaw(uint64_t nameHash, const RawStateParams& params, const std::string& displayName = {});
    uint64_t playRaw(uint64_t nameHash) { return playRaw(nameHash, RawStateParams{}); }
    // Neutral adapter name for playRaw: create a runtime state and make it current.
    uint64_t createState(uint64_t nameHash, const RawStateParams& params = {},
                         const std::string& displayName = {}) {
        return playRaw(nameHash, params, displayName);
    }
    // is_playing(state): the state is the current state of its own segment.
    [[nodiscard]] bool isPlaying(uint64_t stateHash) const;
    // config():states() - the definition's state-name list: authored states in parse order, then
    // one entry per play_raw call (duplicates included).
    [[nodiscard]] std::vector<uint64_t> stateNames();
    [[nodiscard]] std::string stateName(uint64_t stateHash);
    [[nodiscard]] bool hasState(uint64_t stateHash);
    // config():state(name):animations() (slot 10): member clip names in member order; empty for
    // states without members (Empty/Snapshot/Template).
    [[nodiscard]] std::vector<uint64_t> stateAnimations(uint64_t stateHash);
    // set_parameter(<segment>, name, value): the numeric blend weight that selects which <anim> of a
    // state is active. The shipped fps states key these off the WEAPON id — `fps/idle` carries
    // <anim name="m4_idle" weight="m4"/>, <anim name="raging_bull_idle" weight="raging_bull"/>, ... —
    // so without the value every weapon fell back to the state's first <anim> (an M4), which is why
    // a pistol was held like a rifle.
    //
    // Parameter model. Two stores:
    //   * machine globals  - copy of the machine's declared <global> defaults; ONLY existing entries are
    //     changed by setGlobal/setGlobalSoft (an undeclared name is ignored);
    //   * segment overrides - SegmentInstance::overrides, reset to the entering state's <param>
    //     defaults on EVERY enter; setSegmentParameter* only touch the segment whose CURRENT state is
    //     `stateHash` and only names that are one of that state's <param>s.
    // Every setter marks the instance dirty (cleared after the tick). Mix weights see registered
    // defaults -> globals -> the segment's own overrides.
    // set_global: true when the name exists. Only the value + dirty change; the next tick re-weights.
    bool setGlobal(const std::string& name, float value);
    // set_global_soft: value = (1-blend)*cur + blend*v (one-shot lerp). True when the name exists.
    bool setGlobalSoft(const std::string& name, float value, float blend);
    // get_global: 0 on a miss.
    [[nodiscard]] float getGlobal(uint64_t nameHash) const {
        const auto it = m_globals.find(nameHash);
        return it != m_globals.end() ? it->second : 0.f;
    }
    // set_parameter(state, name, v) for one pair. Returns true when an override entry was written.
    // Name "t" additionally drives the TimeBlend t override of `stateHash` (setTimeBlendT).
    bool setSegmentParameter(uint64_t stateHash, uint64_t nameHash, float value);
    // set_parameter_soft one pair: entry = (1-blend)*entry + blend*v. Does NOT handle "t".
    bool setSegmentParameterSoft(uint64_t stateHash, uint64_t nameHash, float value, float blend);
    // get_parameter(state, name): the override of the segment currently playing `stateHash`; 0 on a miss.
    [[nodiscard]] float getSegmentParameter(uint64_t stateHash, uint64_t nameHash) const;
    // Every setter sets this; update() clears it at the end of the tick.
    [[nodiscard]] bool dirty() const { return m_dirty; }
    void trigger(const std::string& name);       // fire every active segment's <key at="trigger">
    void stop();
    void setEnabled(bool enabled) { m_enabled = enabled; }
    [[nodiscard]] bool enabled() const { return m_enabled; }
    // Neutral playback-behaviour options for this machine and its state instances. Defaults preserve
    // the primary target's behaviour (wall-delta state clock, every weighted member contributes).
    void setBehaviorOptions(const AnimationBehaviorOptions& options);
    [[nodiscard]] const AnimationBehaviorOptions& behaviorOptions() const { return m_behavior; }
    // Stop exactly one independent playback layer. Other segments stay alive, which matters when a
    // full-body action retires an armed upper-body pose.
    void stopSegment(uint64_t segmentHash);
    // One animation tick. The state-machine part (natural exits, state clocks, keys) always runs;
    // the animator part (layer/segment fade records, layer removal) runs only when `evaluate` is
    // true and then consumes dt plus the time carried from skipped frames — animation LOD:
    // evaluated frames run animator slot 2; skipped ones only carry dt.
    void update(float dt) { update(dt, true); }
    void update(float dt, bool evaluate);
    // Legacy flat-vector wrapper over evaluateFrame() below: appends the controller root sample as a
    // trailing `root_point` bone. Kept for callers that still take a std::vector<BlendedBonePose>;
    // see evaluateFrame() for the segment layering / partial-blend semantics.
    void evaluate(std::vector<BlendedBonePose>& out) const;
    // PoseFrame evaluation: drives each segment via the polymorphic
    // StateInstance::evaluate(PoseFrame&) (TimeBlend-aware — a mid-window crossfade is a true
    // blend of both children, not the asMix() reach-through evaluate() used to do). evaluate()
    // above is now a thin legacy wrapper over this that re-adds the trailing root_point bone.
    void evaluateFrame(PoseFrame& out) const;
    [[nodiscard]] bool active() const;
    // Is the clip at `pathHash` currently playing (in ANY segment) and not past its end? This is
    // the name-keyed answer Unit:anim_is_playing needs — the engine keys its playing set by name and
    // goes false when a one-shot clip finishes (WaitingForPlayersCamera polls exactly this to
    // release its viewport). active() is the wrong, name-blind answer for that caller.
    [[nodiscard]] bool isClipPlaying(uint64_t pathHash) const;
    // True while a <state> drives playback in ANY segment (as opposed to a bare clip started by
    // anim_play / a menu pose). Callers use it to leave clip choice to the state machine instead of
    // overriding it.
    [[nodiscard]] bool inState() const;
    // Readable name of the "base" segment's current state ("cop/cuffed/idle", ...), empty if
    // none/unresolved. Debug-only: lets callers log what actually got entered without a string table
    // for hashes.
    [[nodiscard]] const std::string& currentStateName() const;
    // Hash of `segmentHash`'s current state (0 = that segment has never been entered). Backs the
    // scripting API's segment-state query — callers use the returned state as the first argument to
    // a follow-up set_parameter(state, name, value) call, and log it on a failed redirect.
    [[nodiscard]] uint64_t segmentState(uint64_t segmentHash) const;
    // True while any live segment's current state authors a full-body root clip
    // (<anim blend_set="all">). The per-GameObject AnimationController latches this to decide whether to
    // retain a completed root sample across a following all_no_root loop — civilian full-body
    // drop/tied poses only, never generic Team AI (whose states never carry blend_set="all").
    [[nodiscard]] bool currentStateAuthorsFullBodyRoot() const;
    // Seek all live segments to `fraction` of each layer's own duration. This is deliberately
    // machine-wide rather than segment-keyed: the scripting API applies it to the base and every
    // upper-body layer in one call.
    void setAnimationTimeAllSegments(float fraction);

    // ---- Segment-relative time and speed queries ----
    // Segment-keyed pure-query reads for Lua `segment_relative_time` / `segment_real_time`
    // (copmovement.lua:988, a SEGMENT name like Idstring("upper_body")). Lookup-only: they never
    // insert `segmentHash` into m_segmentOrder (the FIXED layering-priority list evaluate() uses),
    // so a query landing before ensureOwnLoaded's segment pre-seed pass can neither jump a segment
    // ahead of "base" nor grow m_segments unbounded for arbitrary Lua-supplied names. Neutral on a
    // miss is 0.f — same value the old raw-blender path returned. TimeBlend-safe: reads go through
    // the StateInstance virtual, which reaches through a crossfade rather than replacing it.
    [[nodiscard]] float segmentRelativeTime(uint64_t segmentHash) const {
        const auto it = m_segments.find(segmentHash);
        return it != m_segments.end() && it->second.instance ? it->second.instance->activeTimeFraction() : 0.f;
    }
    [[nodiscard]] float segmentRealTime(uint64_t segmentHash) const {
        const auto it = m_segments.find(segmentHash);
        return it != m_segments.end() && it->second.instance ? it->second.instance->activeTimeSeconds() : 0.f;
    }
    // State-keyed playback-rate multiplier for Lua `get_speed` / `set_speed` (copmovement.lua:992,
    // 1003). These key off a STATE hash — the value play_redirect/segment_state returned — so the
    // lookup walks segments for `currentState == stateHash`, not a segment name. Neutral on a miss
    // is 1.f (get) / no-op (set), matching the old raw-blender path.
    [[nodiscard]] float stateSpeed(uint64_t stateHash) const;
    void setStateSpeed(uint64_t stateHash, float speed);

    // Position of `nameHash` in this instance's sorted state-name index, or -1 if absent. The
    // original binary-searches ONE shared sorted Idstring-hash array per machine; this class never
    // shares state registries across units (see the class comment above), so a per-instance sorted
    // vector built once from m_states is a faithful analog.
    [[nodiscard]] int stateNameToIndex(uint64_t nameHash);
    // Inverse of stateNameToIndex — direct read at `index`. The original has no visible bounds
    // check; returning 0 out-of-range is a safety improvement, not a divergence any shipped caller
    // was found to depend on.
    [[nodiscard]] uint64_t indexToStateName(int index);

    // Decodes neutral states-asset bytes through the registered external decoder and applies them
    // directly to this instance's own state registry (same path as ensureOwnLoaded, bypassing the
    // asset source) — used by tests that need real registered states without a mounted package tree.
    void loadStatesAssetBytes(std::span<const uint8_t> bytes);
    // Test-only: identical to loadStatesAssetBytes, EXCEPT it does not carry the extra
    // `m_stateIndexBuilt = false` safety-net reset. Exists so a regression test can observe the
    // production insert-site invalidation in isolation.
    void registerStatesAssetBytesForTest(std::span<const uint8_t> bytes);
    // Test-only subset source. Exercises the production subset decoder without an asset source.
    void registerSubsetAssetBytesForTest(std::span<const uint8_t> bytes);
    // Test-only inline clip source. Keeps unit tests independent of an asset source and does not
    // mutate real subset registries or the process-wide concrete clip cache.
    void registerTestClip(const std::string& name, uint64_t pathHash, float duration);
    // Same, but with authored tracks so a test can exercise root_point sampling / delta extraction.
    void registerTestClip(const std::string& name, uint64_t pathHash, float duration,
                          std::vector<AnimationTrack> tracks);
    void registerTestClip(const std::string& name, uint64_t pathHash, float duration,
                          std::vector<AnimationTrack> tracks,
                          std::vector<AnimationTrigger> triggers);

    // Test-only: resolve the crossfade time (seconds) for a transition from `fromStateHash` into
    // the state named `toStateHash` — <from> exact match first, then longest <from_group> prefix,
    // else 0. Returns 0 if the to-state is unknown.
    [[nodiscard]] float blendTimeForTest(uint64_t fromStateHash, uint64_t toStateHash) const;

    // Test-only: the resolved template-ancestor chain for a state (outer->inner), or empty.
    [[nodiscard]] std::vector<uint64_t> templateChainForTest(uint64_t stateHash) const;

    // Test-only: the segment's current playback as a mix (controller times/weights), or nullptr.
    [[nodiscard]] const MixStateInstance* segmentMixForTest(uint64_t segmentHash) const {
        const auto it = m_segments.find(segmentHash);
        return it != m_segments.end() && it->second.instance ? it->second.instance->asMix() : nullptr;
    }
    // Test-only: is `nameHash` in the machine's registered variable table?
    [[nodiscard]] bool variableDeclaredForTest(uint64_t nameHash) const {
        return m_declaredNames.contains(nameHash);
    }
    // Test-only: finished/exit flags of the segment (a timeblend must never set them).
    [[nodiscard]] bool segmentFinishedForTest(uint64_t segmentHash) const {
        const auto it = m_segments.find(segmentHash);
        return it != m_segments.end() && (it->second.finished || it->second.finishedNoExit);
    }

    // Test-only: is `segmentHash`'s live playback a MixStateInstance?
    [[nodiscard]] bool segmentInstanceIsMix(uint64_t segmentHash) const;

    // Test-only: is `segmentHash` mid-crossfade — an outgoing layer is still alive or the current
    // layer's fade-in is still running?
    [[nodiscard]] bool segmentIsCrossfadingForTest(uint64_t segmentHash) const;

    // instant_blending for one animatable group (bone): its composite uses the fade TARGETS instead
    // of the current fade values, so it jumps to the destination weights (TARGET path, bitset
    // animator+128 is the original's). It keys this by group name through the machine's group map;
    // here the group is the bone-name hash. No Lua binding yet.
    void setInstantBlending(uint64_t boneHash, bool instant) {
        if (instant) m_instantBones.insert(boneHash); else m_instantBones.erase(boneHash);
    }
    [[nodiscard]] bool instantBlending(uint64_t boneHash) const { return m_instantBones.contains(boneHash); }

    // root_blending (written by the Lua set_root_blending). Default TRUE: the root group runs the
    // NORMAL/TARGET composite (crossfade-weighted,
    // normalised). Only while it is false does the flagged root group run the DELTA path (summed,
    // un-normalised deltas), as CopMovement:set_root_blend does during a cop walk.
    void setRootBlending(bool enabled) { m_rootBlending = enabled; }
    [[nodiscard]] bool rootBlending() const { return m_rootBlending; }
    // The owning definition's group flags (null = no definition known: legacy root_point) and the
    // root/alignment bone they name (0 = the set has no alignment bone, so no root group).
    [[nodiscard]] std::shared_ptr<const RootGroup> rootGroup(bool retry = false) const;
    [[nodiscard]] uint64_t rootBoneHash() const;

    // Test-only layer-stack views: number of live layers (current + outgoing), the segment fade
    // record's current value, and each live layer's {state, fade-in current} oldest first.
    [[nodiscard]] size_t segmentLayerCountForTest(uint64_t segmentHash) const;
    [[nodiscard]] float segmentFadeForTest(uint64_t segmentHash) const;
    [[nodiscard]] std::vector<std::pair<uint64_t, float>> segmentLayersForTest(uint64_t segmentHash) const;

    // Test-only: time in the segment's current state (SegmentInstance::elapsed), 0 if absent.
    [[nodiscard]] float segmentElapsedForTest(uint64_t segmentHash) const {
        const auto it = m_segments.find(segmentHash);
        return it != m_segments.end() ? it->second.elapsed : 0.f;
    }

    // Test-only: duration of the current layer's running fade-in (0 once settled or if absent).
    [[nodiscard]] float segmentBlendDurationForTest(uint64_t segmentHash) const;

    // Test-only: evaluate one segment's layer stack (all live layers blended by their fades) through
    // the PoseFrame path. Empty frame if the segment is absent.
    [[nodiscard]] PoseFrame segmentPoseFrameForTest(uint64_t segmentHash) const;

    // Resolve a subset alias in this machine's own registry.
    uint64_t resolveName(uint64_t nameHash);
    static std::shared_ptr<const AnimationClip> loadClip(uint64_t pathHash);
    // Process-wide asset source installed by the runtime (or a test fixture). Semantic reads route
    // through it; clip loads decode Clip bytes from it and cache successful decodes.
    static void setAssetSource(std::shared_ptr<animation::AnimationAssetSource> source);
    // Optional process-wide clip-resolution override; null restores source-backed decoding.
    static void setClipResolver(animation::AnimationClipResolver resolver);
    // Test-only process-wide read seam used to exercise retry behavior without an asset source.
    static void setResourceReaderForTest(ResourceReadFn reader);
    // Releases process-wide animation caches and hooks before dynamic module DLLs unload.
    static void clearGlobalCaches();

    // ---- Modifiers ----
    // machine:get_modifier(name): the persistent instance, created lazily with the record. Resolved
    // against this machine's animation definition asset (setDefinitionAsset); a name the definition
    // does not declare still yields an inert instance (never enters the animator list, blend() == 0).
    std::shared_ptr<ModifierInstance> getModifier(uint64_t nameHash);
    // force (mode 2) / allow (mode 1) / forbid (mode 0). Effective at the next tick.
    void forceModifier(uint64_t nameHash) { modifierRecord(nameHash).mode = ModifierRecord::Force; }
    void allowModifier(uint64_t nameHash) { modifierRecord(nameHash).mode = ModifierRecord::Allow; }
    void forbidModifier(uint64_t nameHash) { modifierRecord(nameHash).mode = ModifierRecord::Forbid; }
    // set_modifier_blend: one-shot fade time for a change taking effect in the same tick.
    void setModifierBlend(uint64_t nameHash, float seconds) {
        ModifierRecord& r = modifierRecord(nameHash);
        r.blend = seconds;
        r.hasBlend = true;
    }
    // Reference count raised/lowered by a state's <modifier>/<remove_modifier> (none in shipped data).
    void addModifierAllowCount(uint64_t nameHash, int delta) { modifierRecord(nameHash).allowCount += delta; }
    [[nodiscard]] const ModifierRecord* modifierRecordForTest(uint64_t nameHash) const {
        const auto it = m_modifiers.find(nameHash);
        return it == m_modifiers.end() ? nullptr : &it->second;
    }
    // Instances currently in the animator list (definition parse order).
    [[nodiscard]] const std::vector<std::shared_ptr<ModifierInstance>>& animatorModifiers() const {
        return m_animatorModifiers;
    }
    // Runs once per evaluated animator step (the machine arms it at the end of update()):
    // remove finished instances, then for each in list order advance its fade by the animator dt and
    // call `apply`. No-op until the next evaluated update().
    void runModifierPass(const std::function<void(ModifierInstance&)>& apply);

    // Parses `<modifier type="ik">` blocks out of the animation definition asset at `pathHash`
    // (path-keyed process-wide cache, like loadClip — the asset is shared by every unit of that
    // character type). Empty result (never nullptr) if the resource doesn't exist or has no ik
    // modifiers.
    static std::shared_ptr<const std::vector<IkModifier>> loadIkModifiers(uint64_t pathHash);

    // Per-bone blend mask scoped by animation definition asset path and <blend_set> name, or
    // nullptr if that definition declares no such set. Populated as a side effect of
    // loadIkModifiers (both parse the same asset). Test-only injection is instance-local:
    // registerTestBlendSet().
    static std::shared_ptr<const BoneMask> blendSetMask(uint64_t definitionHash,
                                                        uint64_t blendSetNameHash);
    void registerTestBlendSet(const std::string& name, std::shared_ptr<const BoneMask> mask);

    // Current value of a set_global/set_parameter weight (e.g. the stance/archetype globals
    // CopMovement drives — "cop", "ntl", "hos", "husk1".."husk4", "tank", ...). -1 = never set
    // (still at whatever default the state's own <global> gave). Debug peek; modifiers no longer
    // gate on it (the `animatable_set` modifier attribute is not read by the original).
    [[nodiscard]] float paramValue(uint64_t nameHash) const {
        const auto it = m_globals.find(nameHash);
        return it != m_globals.end() ? it->second : -1.f;
    }

    // Is extension flag `keyHash` currently set to `valueHash`? Extension keys update this
    // key->value map immediately when they fire; this neutral query backs runtime-specific readers
    // (for example the head-look IK freeze in GameObject::updateAnimation, where an authored
    // extension key marks Head as driven by a LookAt/IK controller on top of the base clip). See
    // fireKeys/fireKeysOf and the extension key fields in AnimStateKey.
    [[nodiscard]] bool hasExtension(uint64_t keyHash, uint64_t valueHash) const {
        const auto it = m_extensions.find(keyHash);
        return it != m_extensions.end() && it->second == valueHash;
    }

    struct ActiveSegmentSnapshot {
        uint64_t segmentHash = 0;
        uint64_t stateHash = 0;
        std::string stateName;
        float elapsed = 0.f;
        float speed = 1.f;
        bool looping = false;
    };

    [[nodiscard]] std::vector<ActiveSegmentSnapshot> activeSegments() const;
    [[nodiscard]] std::vector<std::pair<uint64_t, float>> globalVariables() const;
    [[nodiscard]] std::vector<uint64_t> availableRedirects() const;

private:
    struct SegmentInstance;  // defined below
    bool registerSubsetBytes(std::span<const uint8_t> bytes);
    bool loadSubset(uint64_t pathHash);
    // Discover the matching <animation_set>'s subset paths in the owning animation definition.
    // A failed resource read remains retryable; registered aliases stay local to this machine.
    bool loadDefinitionSubsets();
    // Parse this instance's OWN machine file (m_machineFile) and the `<states file=..>` it declares
    // into m_states/m_stateToAnimName/m_redirectToState/m_paramToAnim. No-op past the first call
    // (m_ownLoaded) and if m_machineFile is still 0 (setMachineAsset not called / unit has no rig).
    void ensureOwnLoaded();
    // Consume one neutral decoded states asset into this instance's own maps (used for the machine
    // file's own root and each states file it references).
    void applyParsedStates(const animation::ParsedStatesAsset& asset);
    uint64_t resolveRedirect(uint64_t redirectHash);       // -> clip path hash (0 = unresolved)
    uint64_t resolveRedirectState(uint64_t redirectHash);  // -> state name hash (0 = unresolved)
    uint64_t resolvePose(uint64_t poseHash);               // blend-weight param -> clip path hash
    // Enter `stateHash`: fire its enter keys, play its clip (in ITS OWN segment's slot, see
    // segmentFor) with the state's own loop flag, and make it that segment's current state. `depth`
    // guards a pathological <exit> chain from recursing without bound.
    bool enterState(uint64_t stateHash, int depth = 0, float startSeconds = 0.f);
    // Fire `stateHash`'s <keys> of kind `at` — regardless of which segment it belongs to; a state's
    // keys always exist, this doesn't touch playback.
    void fireKeys(uint64_t stateHash, AnimStateKey::At at, const std::string& triggerName = {}) const;
    // Fire exactly `stateHash`'s own <keys> of kind `at` (no template inheritance). fireKeys() wraps
    // this with the template-ancestor walk.
    void fireKeysOf(uint64_t stateHash, AnimStateKey::At at, const std::string& triggerName) const;
    void fireCrossedTriggerKeysForSegment(uint64_t segmentHash, uint64_t stateHash,
                                          const StateInstance& triggerSource,
                                          const StateInstance* expectedInstance,
                                          uint64_t expectedGeneration,
                                          bool outgoingOwner) const;
    // Natural-exit leave tail over [relTime, 1.0): time and trigger keys of `stateHash` in authored
    // order, template keys first.
    void fireLeaveTailKeys(uint64_t stateHash, const StateInstance& inst) const;
    void fireTimedKeys(uint64_t segmentHash, uint64_t stateHash, uint64_t expectedGeneration,
                       double beforeTraversal, double afterTraversal,
                       float durationSeconds, bool looping) const;
    // Every <anim> of `stateHash` whose weight parameter currently resolves > 0 (or is
    // unconditional), as a ready-to-blend clip+weight list — authored type="mix"/"mixloop" plays
    // ALL of them simultaneously, not just the dominant one. Falls back to the state's first
    // resolvable <anim> at full weight when nothing is currently non-zero, so an un-parameterised or
    // not-yet-set state doesn't go silent.
    void selectMixClips(uint64_t stateHash, std::vector<MixMember>& out) const;
    // Push registered defaults, the machine globals and `seg`'s own overrides into `inst` so its
    // weight expressions re-evaluate, then re-sample at the current phase.
    void refreshMix(const SegmentInstance& seg, StateInstance& inst) const;
    // Re-evaluate one live segment's current mix after a parameter change (no re-configure).
    void refreshSegment(SegmentInstance& seg);
    // Shared-variable-table view for speed / <to> evaluation: globals, then `seg`'s overrides
    // (nullptr = globals only).
    [[nodiscard]] std::unordered_map<uint64_t, float> evalVars(const SegmentInstance* seg) const;
    // TimeBlend `t` override (state slot 22): writes the definition's shared override
    // cell whether or not the state is current; never reset by enter/start/leave. -1 = authored times.
    void setTimeBlendT(uint64_t stateHash, float value);
    // The `t` override cell of the timeblend state `stateHash` of machine definition `machineFile`.
    // PetrolEngine StateDefs are per machine INSTANCE (m_states), while the original keeps the
    // override on the shared definition object, so the cell is looked up in a process-wide registry keyed by
    // (machine file, state). Without a machine file (hand-built/test machines) the cell is private.
    static std::shared_ptr<TimeBlendOverride> sharedTimeOverride(uint64_t machineFile, uint64_t stateHash);
    // The segment whose current state is `stateHash`, or nullptr.
    [[nodiscard]] SegmentInstance* segmentOfState(uint64_t stateHash);
    [[nodiscard]] const SegmentInstance* segmentOfState(uint64_t stateHash) const;
    // Target state for `redirectHash`, checked against EVERY currently-active segment's current
    // state (a redirect name isn't itself segment-tagged — only the STATE it resolves to is) plus
    // the machine template. <to> entries are state-local, so this is the only correct way to read
    // them.
    [[nodiscard]] uint64_t transitionFrom(uint64_t redirectHash) const;
    // Alternative selection for one <to> entry.
    // `owner` = segment owning the redirecting state: its overrides join the globals.
    uint64_t pickTransitionAlt(const std::vector<StateDef::TransitionAlt>& alts,
                               const SegmentInstance* owner) const;

    // Crossfade time (seconds) for a transition from `fromStateHash` into `to`: `to.blendFrom.exact`
    // lookup first; else the `to.blendFrom.groups` entry matching the LONGEST '/'-delimited path
    // prefix of the from state's name (looked up in m_states); else 0.
    [[nodiscard]] float resolveBlendTime(uint64_t fromStateHash, const StateDef& to) const;

    // The state's own <exit> target, or — when it has none — the first non-zero <exit> target
    // found walking its template chain inner->outer (most specific wins). 0 if none anywhere.
    // <exit> on a template_state is parsed into that template's own StateDef; this lets a
    // concrete descendant use it (e.g. civilian/drop/group3/enter/* -> civilian/drop/group3/loop).
    // NOTE: NOT idempotent — a state (or inherited template) with multiple weighted <exit>
    // alternatives advances the process-global weighted-pick LCG on every call, so calling this
    // twice can return different answers. `const` but observably stateful; hence no [[nodiscard]].
    uint64_t pickExitState(uint64_t stateHash) const;

    // Build m_templateChains for every state in m_states, once. Idempotent; const-safe (only the
    // mutable cache). Called lazily by fireKeys / transitionFrom.
    void ensureTemplateChains() const;

    // One segment's independent playback slot (base, upper_body, upper_body_ext, ...). A machine
    // plays several of these at once per unit — see the StateDef::segment comment for why.
    // Per-segment layer stack. The original segment is a flat list of controllers, one per playing
    // clip, each with its own fade-in record, plus one segment fade record. Here a LAYER is the set of
    // controllers one state started (they share their fade-in: same blend, same start time):
    //   * `instance` + `fadeIn`  — the current state's layer;
    //   * `outgoing`             — every layer left by a transition and still fading out (oldest
    //                              first); any number may overlap, each on its own record;
    //   * `segFade`              — the segment record (coverage multiplier).
    // Leaving a state starts fade-in -> 0 on EVERY live layer and on `segFade` over the leave blend
    // (never-extend rule, FadeRecord::startTo); the entering state starts its own layer 0 -> 1 and
    // re-targets `segFade` -> 1 over its blend-in. A layer is destroyed once its fade-in target and
    // current are both 0. An Empty state adds no layer, so the segment fades out.
    struct OutgoingLayer {
        std::unique_ptr<StateInstance> instance;
        uint64_t state = 0;
        FadeRecord fadeIn;
    };
    struct SegmentInstance {
        std::unique_ptr<StateInstance> instance;
        uint64_t currentState = 0;  // hash of the active <state name=..> in THIS segment; 0 = none
        uint64_t generation = 0;    // increments on every enter, including replay of the same state
        bool exitFired = false;     // exit keys already dispatched for currentState
        FadeRecord fadeIn = FadeRecord::at(1.f);
        FadeRecord segFade;         // segment records start at 0
        std::vector<OutgoingLayer> outgoing;
        // Key kind 7 (`at="full_blend"`) fires only after this incoming state has supplied
        // one fully weighted pose. `ready` is armed at the end of that update and dispatched at the
        // start of the next one, allowing GameObject::updateAnimation to apply the pose in between.
        uint64_t fullBlendState = 0;
        bool fullBlendReady = false;
        // Per-segment runtime record fields:
        //   exitTarget      <exit> chosen ONCE at enter
        //   elapsed         time in state; wall dt or speed*dt per AnimationBehaviorOptions
        //   enterTick       tick in which the state was entered by the tick itself; such a state
        //                   does not advance in that tick
        //   finished        natural end reached with an exit pending — performed at the start of
        //                   the NEXT tick (tick step 2)
        //   finishedNoExit  natural end without an exit: segment released next tick if a
        //                   lower-index segment is busy
        uint64_t exitTarget = 0;
        float elapsed = 0.f;
        uint64_t enterTick = ~0ull;
        bool finished = false;
        bool finishedNoExit = false;
        // set_speed was called on this segment's state: the per-frame `speed` expression no longer
        // writes the speed. Reset on every enter.
        bool speedOverridden = false;
        // Segment parameter overrides: reset to the entering state's <param> defaults on every
        // enter; lives while that state stays current.
        std::vector<std::pair<uint64_t, float>> overrides;
    };
    // Existing slot for `segmentHash`, or a freshly-created one (recorded in m_segmentOrder in
    // first-seen order, which evaluate() uses as its layering order).
    SegmentInstance& segmentFor(uint64_t segmentHash);
    // Leave fade: move the current layer to `outgoing`, start every live layer's fade-in and the
    // segment record toward 0 over `blend`, drop layers already at 0.
    static void fadeOutSegment(SegmentInstance& seg, float blend);
    // Destroy outgoing layers whose fade-in reached target 0 / current 0.
    static void pruneDeadLayers(SegmentInstance& seg);
    // One segment's pose: every layer (outgoing + current) averaged JOINTLY with weights
    // fadeIn x raw member weight, coverage = segFade x clamp(Σ fadeIn x raw weight, 0, 1).
    // Bones in m_instantBones use the fade TARGETS (instant_blending, TARGET path).
    void evaluateSegment(const SegmentInstance& seg, PoseFrame& out) const;
    // Bones part of evaluateFrame (segment composite); the root comes from the DELTA path.
    void compositeBones(PoseFrame& out) const;
    // DELTA root composite over every segment/layer controller.
    void stepRootMotion();
    // The segment's MixStateInstance, created on demand. Every current call site plays a mix.
    MixStateInstance& segMix(SegmentInstance& seg);

    // Animation tick counter and "inside update()" flag (see SegmentInstance::enterTick).
    uint64_t m_tick = 0;
    bool m_inTick = false;
    // Animator time carried from LOD-skipped frames (consumed by the next evaluated update).
    float m_carriedDt = 0.f;
    // Animator root transform in the unit-local frame, persistent: the
    // DELTA composite adds to it each evaluated step. Identity until the first root result.
    RigidXf m_animatorRoot;
    bool m_rootBlending = true;
    mutable std::shared_ptr<const RootGroup> m_rootGroupCache;
    mutable uint64_t m_rootGroupDef = 0;   // definition m_rootGroupCache was resolved for
    bool m_rootValid = false;
    RootDeltaSample m_rootDelta;
    // The machine's very first enter is instant: blend 0 through the (State*)-1 sentinel.
    // Consumed by that enter.
    bool m_instantNextEnter = false;
    std::unordered_set<uint64_t> m_instantBones;
    // <exit> pick at enter: each name repeated int(weight) times, uniform LCG draw.
    uint64_t chooseExitAtEnter(uint64_t stateHash) const;
    // Crossfade seconds for the natural exit from `fromState` to `toState`.
    float exitBlendSeconds(uint64_t fromState, uint64_t toState) const;
    // Leave the segment's current state without entering another one (exit keys, clear).
    void releaseSegment(SegmentInstance& seg);

    bool m_hasStance = false;
    // Instance enable flag: pauses the entire update path without destroying playback.
    bool m_enabled = true;
    AnimationBehaviorOptions m_behavior;
    // Bare playPath calls have no authored state/index, so this instance owns their layer identity.
    // 0 remains the unset sentinel used by the blender interface.
    uint64_t m_nextPlayPathMemberId = 1;
    uint64_t m_definitionAsset = 0;
    ModifierRecord& modifierRecord(uint64_t nameHash);
    void tickModifierRecords();
    void enableModifier(ModifierRecord& rec);
    std::unordered_map<uint64_t, ModifierRecord> m_modifiers;
    std::vector<std::shared_ptr<ModifierInstance>> m_animatorModifiers;   // ascending def serial
    float m_modifierPassDt = 0.f;
    bool m_modifierPassDue = false;
    uint64_t m_animationSetNameHash = 0;
    bool m_definitionSubsetsKnown = false;
    std::unordered_map<uint64_t, std::shared_ptr<const BoneMask>> m_testBlendSets;
    std::unordered_map<uint64_t, uint64_t> m_segmentParent;   // <segment name parent=..>: segment -> parent
    // This instance's own state-machine asset (see setMachineAsset) and whether ensureOwnLoaded
    // has already run (guards re-parsing every call; distinct from "did it find anything", since a
    // unit with no rig legitimately has m_machineFile == 0 forever).
    uint64_t m_machineFile = 0;
    bool m_ownLoaded = false;
    // This instance's OWN registries. State names come from the machine's `<states file=..>` list;
    // clip aliases come from the animation definition's `<animation_set><subset file=..>` list.
    std::unordered_map<uint64_t, uint64_t> m_redirectToState;  // <to name=> -> <to redirect=> state
    std::unordered_map<uint64_t, uint64_t> m_animNameToPath;
    std::unordered_map<uint64_t, uint64_t> m_animBlendSetName;
    std::unordered_map<uint64_t, bool> m_animExcludesRootPoint;
    std::unordered_set<uint64_t> m_subsetsSeen;
    std::vector<uint64_t> m_subsetPaths;
    std::unordered_map<uint64_t, uint64_t> m_testAnimNameToPath;
    std::unordered_map<uint64_t, std::shared_ptr<AnimationClip>> m_testClips;
    std::unordered_map<uint64_t, uint64_t> m_stateToAnimName;  // state name -> first <anim name>
    std::unordered_map<uint64_t, uint64_t> m_paramToAnim;      // blend-weight param -> <anim name>
    std::unordered_map<uint64_t, StateDef> m_states;           // state name -> parsed state
    // The definition's state-name list (config():states()): parse order, then play_raw appends.
    std::vector<uint64_t> m_stateNames;
    // play_raw states live on the SHARED machine definition in the original (stateMap + name list), while
    // m_states is per instance: a process-wide registry keyed by machine file holds the latest raw
    // StateDef per name; every instance of that file replays what it has not seen yet
    // (syncSharedRawStates, called from ensureOwnLoaded). Without a machine file it stays local.
    uint64_t m_rawVersionSeen = 0;
    size_t m_rawNamesSeen = 0;
    void syncSharedRawStates();
    // Install a play_raw state in this instance (m_states replace + the `t` variable of a TimeBlend).
    void installRawState(uint64_t nameHash, StateDef def, float tDefault);
    // The machine's `type="template_state"` root, named by the first path segment of a state name
    // ("fps/cuffed/idle" -> "fps"). It carries the transitions shared by every state of that machine,
    // which a state's own <to> entries override. Remembered so a redirect issued between states still
    // resolves against the right machine.
    uint64_t m_machineTemplate = 0;
    std::unordered_map<uint64_t, SegmentInstance> m_segments;  // segment name hash -> its own playback
    std::vector<uint64_t> m_segmentOrder;  // first-seen order (evaluate()'s bone-override layering)
    // Machine globals: instance copy of the declared <global> defaults.
    std::unordered_map<uint64_t, float> m_globals;
    bool m_dirty = false;
    // Per-definition variable table, names in XML parse order. An expression compiled before a
    // name is registered has that identifier dropped. `m_registeredDefaults` is the value a name
    // reads while no store holds a live value for it (attribute default splatted).
    std::unordered_set<uint64_t> m_declaredNames;
    std::unordered_map<uint64_t, float> m_registeredDefaults;
    // Current state speed: the compiled expression against the live variables, else the parsed value.
    // Speed reads the shared last-writer table (Base enter/update write nothing, so it holds
    // whatever the last Mix update / <to> pick / tick start left). Modelled as globals then the
    // segment's own overrides; differs only when another segment's <param> shares a name.
    [[nodiscard]] float evalStateSpeed(const StateDef& d, const SegmentInstance* seg) const;
    // Extension flags set by extension keys (extensionKey hash -> extensionValue hash). mutable:
    // firing keys is const (called from update()'s const-ish read path), but recording a flag
    // mutates this map.
    mutable std::unordered_map<uint64_t, uint64_t> m_extensions;

    // stateHash -> ordered outer->inner list of `isTemplate` state hashes whose name is a strict
    // path-segment prefix of the state's name (see ensureTemplateChains). Every m_states key gets an
    // entry. mutable + guard: fireKeys / transitionFrom are const but need this built on first use.
    mutable std::unordered_map<uint64_t, std::vector<uint64_t>> m_templateChains;
    mutable bool m_templateChainsBuilt = false;
    KeyEventFn m_keyEventCb;
    mutable std::vector<AnimKeyEvent> m_keyQueue;
    bool m_manualKeyFlush = false;
    void queueKeyEvent(AnimKeyEvent event) const { m_keyQueue.push_back(std::move(event)); }
    void queueCallbackKey(const std::string& className, const std::string& callback,
                          const std::string& p1, const std::string& p2,
                          const std::string& p3) const;
    void fireExtensionKey(const AnimStateKey& key) const;
    struct FlushOnReturn {
        AnimationStateMachine& sm;
        ~FlushOnReturn() { sm.flushKeyEvents(); }
    };

    // Sorted state-name-hash index for stateNameToIndex/indexToStateName, built lazily from
    // m_states on first use (see ensureStateIndex). mutable because the const query paths
    // (stateNameToIndex/indexToStateName are non-const here but future const callers may want the
    // read-only lookup) build it on demand.
    mutable std::vector<uint64_t> m_stateIndex;
    mutable bool m_stateIndexBuilt = false;
    void ensureStateIndex() const;
};

} // namespace render

#endif
