// AnimationBlender::isPlaying is the name/clip-keyed "is this clip playing" query.
// It answers false as soon as a non-looping clip's playhead passes its end rather than falling
// back to "is any animation running", which would remain true for an object looping an idle and
// would keep viewport-priority logic from releasing its viewport. These tests cover that contract.
#include "test_main.hpp"
#include "render/Animation.hpp"
#include "render/AnimationStateMachine.hpp"
#include "render/StateInstance.hpp"
#include "core/Math/Hash64.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

using render::AnimationBlender;
using render::AnimationClip;

namespace {
    std::shared_ptr<AnimationClip> makeClip(float duration) {
        auto c = std::make_shared<AnimationClip>();
        c->duration = duration;
        return c;
    }

}

// A one-shot clip is "playing" mid-timeline and stops being playing once its playhead reaches the
// end — the transition callers poll to release a viewport.
TEST_CASE(blender_oneshot_stops_playing_at_its_end) {
    render::MixStateInstance m;
    const uint64_t CAM = 0x1234;
    m.configure({{makeClip(1.0f), CAM, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/false);

    m.advance(0.5f);
    CHECK(m.isClipPlaying(CAM));       // mid-clip

    m.advance(1.0f);                // advance well past the 1.0s duration
    CHECK(!m.isClipPlaying(CAM));      // finished -> no longer playing
}

// A different clip id is never reported as playing, even while something else runs.
TEST_CASE(blender_unrelated_clip_id_is_not_playing) {
    render::MixStateInstance m;
    m.configure({{makeClip(1.0f), 0x1234, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/false);
    m.advance(0.1f);
    CHECK(!m.isClipPlaying(0x9999));
}

// A zero-length clip is NOT playing — the test is gated on `length > 0` and otherwise reports
// not-playing. A clip whose duration failed to parse must not read as one that never ends.
TEST_CASE(blender_zero_length_clip_is_not_playing) {
    render::MixStateInstance m;
    const uint64_t Z = 0x4321;
    m.configure({{makeClip(0.0f), Z, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/false);
    m.advance(0.016f);
    CHECK(!m.isClipPlaying(Z));
}

// A looping clip stays "playing" indefinitely — the loop shortcut returns true.
TEST_CASE(blender_looping_clip_is_always_playing) {
    render::MixStateInstance m;
    const uint64_t IDLE = 0x5678;
    m.configure({{makeClip(1.0f), IDLE, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/true);
    m.advance(5.0f);                // several cycles past the duration
    CHECK(m.isClipPlaying(IDLE));
}

// Playback-rate behavior: speed() defaults to 1.f with no active layer, and setSpeed scales how
// fast the active layer's playhead advances in update(dt).
TEST_CASE(blender_speed_defaults_to_one_with_no_active_layer) {
    AnimationBlender b;
    CHECK(b.speed() == 1.0f);
}

TEST_CASE(blender_set_speed_round_trips_through_get_speed) {
    render::MixStateInstance m;
    m.configure({{makeClip(4.0f), 0xAAA, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/true);
    m.setSpeed(2.0f);
    CHECK(m.speed() == 2.0f);
}

TEST_CASE(blender_set_speed_actually_scales_playback_rate) {
    render::MixStateInstance m;
    m.configure({{makeClip(10.0f), 0xBBB, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/true);
    m.setSpeed(2.0f);
    m.advance(1.0f);  // at 2x speed, 1 real second should advance the clip 2 seconds
    CHECK(m.activeTimeSeconds() > 1.9f && m.activeTimeSeconds() < 2.1f);
}

TEST_CASE(blender_default_speed_of_one_advances_playhead_at_realtime) {
    render::MixStateInstance m;
    m.configure({{makeClip(10.0f), 0xCCC, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/true);
    m.advance(1.0f);
    CHECK(m.activeTimeSeconds() > 0.9f && m.activeTimeSeconds() < 1.1f);
}

// segment_relative_time (copmovement.lua:988) needs a real normalized fraction, not the previous
// hardcoded 0.f.
TEST_CASE(blender_active_time_fraction_is_zero_with_no_active_layer) {
    AnimationBlender b;
    CHECK(b.activeTimeFraction() == 0.0f);
}

TEST_CASE(blender_active_time_fraction_reflects_real_playhead_position) {
    render::MixStateInstance m;
    m.configure({{makeClip(4.0f), 0xDDD, "", 1.f, std::nullopt, true, nullptr, false}}, /*loop=*/true);
    m.advance(1.0f);  // 1s of a 4s clip -> 0.25
    CHECK(m.activeTimeFraction() > 0.24f && m.activeTimeFraction() < 0.26f);
}

TEST_CASE(blender_all_no_root_excludes_root_point_but_keeps_the_body_pose) {
    const uint64_t ROOT_POINT = core::math::Hash64::hashString("root_point", 0);
    constexpr uint64_t HIPS = 0xA11CE002;
    auto clip = makeClip(1.0f);
    clip->tracks = {
        {ROOT_POINT, {{0.f, 0.f, 0.f, 0.f}}, {}},
        {HIPS,       {{0.f, 2.f, 0.f, 0.f}}, {}},
    };

    AnimationBlender b;
    AnimationBlender::MixEntry entry{clip, 1.f, 0xA11CE003};
    entry.excludeRootPoint = true;  // authored subset blend_set="all_no_root"
    b.setMix({entry}, {0.f}, true);

    std::vector<render::BlendedBonePose> pose;
    b.evaluate(pose);
    const auto hasBone = [&pose](uint64_t bone) {
        return std::any_of(pose.begin(), pose.end(), [bone](const auto& p) { return p.boneNameHash == bone; });
    };
    CHECK(!hasBone(ROOT_POINT));
    CHECK(hasBone(HIPS));
}

TEST_CASE(blender_all_emits_root_sample_separately_from_skeleton_bones) {
    const uint64_t ROOT_POINT = core::math::Hash64::hashString("root_point", 0);
    constexpr uint64_t HIPS = 0xA11CE102;
    auto clip = makeClip(1.0f);
    clip->tracks = {
        {ROOT_POINT, {{0.f, 4.f, 5.f, 6.f}}, {}},
        {HIPS,       {{0.f, 7.f, 8.f, 9.f}}, {}},
    };

    AnimationBlender b;
    b.setMix({{clip, 1.f, 0xA11CE103}}, {0.f}, true);

    render::PoseFrame frame;
    b.evaluateFrame(frame);
    CHECK(frame.root.hasPosition);
    CHECK(frame.root.px == 4.f && frame.root.py == 5.f && frame.root.pz == 6.f);
    CHECK(frame.bones.size() == 1);
    if (!frame.bones.empty()) CHECK(frame.bones.front().boneNameHash == HIPS);
}

// Task 5 (animation-controller plan): per-bone blend masks. resolveBlendSet() expands an
// .animation_def <blend_set>'s alias/name rows against the animatable_set into a per-bone weight
// map — cop_def's `upper_body` keeps `all` at 1, attenuates Spine2/Spine1/Spine, and zeros the
// `legs` and `root` alias groups.
TEST_CASE(blend_set_upper_body_resolves_to_attenuated_spine_and_zeroed_legs_and_root) {
    const auto H = [](const char* s) { return core::math::Hash64::hashString(s, 0); };
    const std::unordered_map<uint64_t, std::vector<uint64_t>> aliases = {
        {H("root_point"), {H("all"), H("root")}},
        {H("Hips"),       {H("all"), H("legs")}},
        {H("Spine"),      {H("all"), H("upper")}},
        {H("Spine2"),     {H("all"), H("upper")}},
        {H("LeftArm"),    {H("all"), H("upper"), H("arm_l")}},
    };
    const std::vector<render::BlendSetEntry> rows = {
        {true,  H("all"),    1.00f},
        {false, H("Spine2"), 0.85f},
        {false, H("Spine"),  0.25f},
        {true,  H("legs"),   0.00f},
        {true,  H("root"),   0.00f},
    };
    const render::BoneMask mask = render::resolveBlendSet(rows, aliases);
    CHECK(std::fabs(mask.weightFor(H("LeftArm")) - 1.00f) < 1e-6f);
    CHECK(std::fabs(mask.weightFor(H("Spine2")) - 0.85f) < 1e-6f);
    CHECK(std::fabs(mask.weightFor(H("Spine"))  - 0.25f) < 1e-6f);
    CHECK(mask.weightFor(H("Hips")) == 0.0f);        // `legs` alias row -> 0
    CHECK(mask.weightFor(H("root_point")) == 0.0f);  // `root` alias row -> 0
}

// SceneModelAnimator builds controllers only for names in the animation_def's animatable_set.
// A clip may physically contain more named tracks, but an out-of-set track never gets an animator
// group and therefore must not reach the SceneNode hierarchy.
TEST_CASE(blend_set_suppresses_tracks_outside_its_animatable_set) {
    const auto H = [](const char* s) { return core::math::Hash64::hashString(s, 0); };
    const std::unordered_map<uint64_t, std::vector<uint64_t>> aliases = {
        {H("Spine2"),  {H("all")}},
        {H("LeftArm"), {H("all")}},
    };
    const std::vector<render::BlendSetEntry> rows = {
        {true, H("all"), 1.f},
    };

    const render::BoneMask mask = render::resolveBlendSet(rows, aliases);
    CHECK(mask.weightFor(H("Spine2")) == 1.f);
    CHECK(mask.weightFor(H("LeftArm")) == 1.f);
    CHECK(mask.weightFor(H("unlisted_parent_helper")) == 0.f);
}

// An upper-body-masked rifle layer moves Spine/arm bones but leaves Hips/legs on the base pose.
TEST_CASE(blender_upper_body_layer_moves_spine_and_arm_but_leaves_hips_and_legs) {
    const auto H = [](const char* s) { return core::math::Hash64::hashString(s, 0); };
    auto base = makeClip(1.0f);
    base->tracks = {
        {H("Hips"),     {{0.f, 0.f, 1.f, 0.f}}, {}},
        {H("Spine2"),   {{0.f, 0.f, 1.f, 0.f}}, {}},
        {H("LeftArm"),  {{0.f, 0.f, 1.f, 0.f}}, {}},
        {H("LeftUpLeg"),{{0.f, 0.f, 1.f, 0.f}}, {}},
    };
    auto rifle = makeClip(1.0f);
    rifle->tracks = {
        {H("Hips"),     {{0.f, 0.f, 5.f, 0.f}}, {}},
        {H("Spine2"),   {{0.f, 0.f, 5.f, 0.f}}, {}},
        {H("LeftArm"),  {{0.f, 0.f, 5.f, 0.f}}, {}},
        {H("LeftUpLeg"),{{0.f, 0.f, 5.f, 0.f}}, {}},
    };
    auto mask = std::make_shared<render::BoneMask>();
    mask->weights = {{H("Spine2"), 1.f}, {H("LeftArm"), 1.f}, {H("Hips"), 0.f}, {H("LeftUpLeg"), 0.f}};

    AnimationBlender b;
    AnimationBlender::MixEntry baseE{base, 1.f, 1};
    AnimationBlender::MixEntry rifleE{rifle, 1.f, 2};
    baseE.memberId = 0x201;
    rifleE.memberId = 0x202;
    rifleE.mask = mask;
    b.setMix({baseE, rifleE}, {0.f, 0.f}, true);

    std::vector<render::BlendedBonePose> pose;
    b.evaluate(pose);
    const auto py = [&](uint64_t bone) {
        for (const auto& p : pose) if (p.boneNameHash == bone) return p.py;
        return -999.f;
    };
    // Masked in: rifle contributes fully -> equal-weight blend of base(1) and rifle(5) = 3.
    CHECK(std::fabs(py(H("Spine2"))  - 3.f) < 1e-4f);
    CHECK(std::fabs(py(H("LeftArm")) - 3.f) < 1e-4f);
    // Masked out: rifle contributes 0 -> the bone stays on the base idle pose.
    CHECK(std::fabs(py(H("Hips"))     - 1.f) < 1e-4f);
    CHECK(std::fabs(py(H("LeftUpLeg")) - 1.f) < 1e-4f);
}

// Palette construction reads and inverts the root bone's live matrix on every build.
TEST_CASE(skin_palette_is_live_root_relative) {
    using render::Matrix4x4;
    const Matrix4x4 id = Matrix4x4::identity();
    const Matrix4x4 gs = Matrix4x4::identity();  // globalSkinTransform is identity for these rigs

    // A 90-degree yaw about Y — the sort of transform the LIVE root bone (e.g. Hips) holds while a
    // full-body clip plays.
    const Matrix4x4 yaw90 = Matrix4x4::fromAxes(0.f, 0.f, -1.f,
                                                0.f, 1.f, 0.f,
                                                1.f, 0.f, 0.f,
                                                0.f, 0.f, 0.f);

    const Matrix4x4 rootRel = render::rootRelativeSkin(yaw90, gs);
    const Matrix4x4 paletteRoot = render::skinBoneMatrix(id, yaw90, rootRel, 1.0f);
    for (int i = 0; i < 16; i++) CHECK(std::fabs(paletteRoot.m[i] - id.m[i]) < 1e-5f);

}

// Vertex blend indices are kept local to each RenderAtom. Two atoms may therefore interpret
// local index zero through different mappings even when they share the same Geometry vertex data.
TEST_CASE(atom_skin_palette_maps_the_same_local_index_independently_per_atom) {
    using render::Matrix4x4;
    std::vector<Matrix4x4> global(3, Matrix4x4::identity());
    global[0].setTranslation(10.f, 0.f, 0.f);
    global[1].setTranslation(20.f, 0.f, 0.f);
    global[2].setTranslation(30.f, 0.f, 0.f);

    const auto first = render::atomSkinPalette(global, {2, 0});
    const auto second = render::atomSkinPalette(global, {1, 2});

    CHECK(first.size() == 2);
    CHECK(second.size() == 2);
    CHECK(std::fabs(first[0].m[12] - 30.f) < 1e-5f);
    CHECK(std::fabs(second[0].m[12] - 20.f) < 1e-5f);
}

TEST_CASE(atom_skin_palette_uses_identity_for_an_invalid_global_mapping) {
    using render::Matrix4x4;
    std::vector<Matrix4x4> global(1, Matrix4x4::identity());
    global[0].setTranslation(10.f, 20.f, 30.f);

    const auto atom = render::atomSkinPalette(global, {0, 99});

    CHECK(atom.size() == 2);
    CHECK(std::fabs(atom[0].m[12] - 10.f) < 1e-5f);
    const Matrix4x4 identity = Matrix4x4::identity();
    for (int i = 0; i < 16; ++i) CHECK(std::fabs(atom[1].m[i] - identity.m[i]) < 1e-5f);
}

// segment_real_time (copactionwalk.lua:1521 etc.) needs real elapsed seconds, distinct from the
// normalized fraction above.
TEST_CASE(blender_active_time_seconds_is_zero_with_no_active_layer) {
    AnimationBlender b;
    CHECK(b.activeTimeSeconds() == 0.0f);
}

// Distinct authored members can reuse one cached .animation clip.
// The masks split it into legs and upper-body contributions; both must survive.
// Without separate member IDs, a zero-weight sibling would otherwise erase one contribution.
TEST_CASE(set_mix_keeps_two_authored_members_for_one_clip) {
    auto clip = makeClip(1.0f);
    clip->tracks = { {0x1A, {{0.f,0,1,0}}, {}}, {0x1B, {{0.f,0,1,0}}, {}} };
    auto legs = std::make_shared<render::BoneMask>();  legs->weights  = { {0x1A, 1.f}, {0x1B, 0.f} };
    auto upper = std::make_shared<render::BoneMask>(); upper->weights = { {0x1A, 0.f}, {0x1B, 1.f} };

    AnimationBlender b;
    AnimationBlender::MixEntry e1{clip, 1.f, 0xAA}; e1.mask = legs;  e1.memberId = 0x301;
    AnimationBlender::MixEntry e2{clip, 1.f, 0xAA}; e2.mask = upper; e2.memberId = 0x302;
    b.setMix({e1, e2}, {0.f, 0.f}, true);

    std::vector<render::BlendedBonePose> pose;
    b.evaluate(pose);
    bool a1 = false, a1b = false;
    for (auto& p : pose) { if (p.boneNameHash == 0x1A) a1 = true; if (p.boneNameHash == 0x1B) a1b = true; }
    CHECK(a1); CHECK(a1b);   // both masked halves present — layers not collapsed
}

// A lone masked member with a fractional blend_set weight must report that weight as `coverage`
// (how strongly it asserts the bone), NOT have it normalised back to 1 the way the pose value is.
// Binary masks (weight 1) report coverage 1 — unchanged.
TEST_CASE(blender_fractional_mask_weight_survives_as_bone_coverage) {
    using core::math::Hash64;
    const uint64_t SPINE2 = Hash64::hashString("Spine2", 0);
    const uint64_t LARM   = Hash64::hashString("LeftArm", 0);

    render::AnimationTrack spine2; spine2.boneNameHash = SPINE2;
    spine2.positionKeys = {{0.f, 3.f, 0.f, 0.f}, {1.f, 3.f, 0.f, 0.f}};
    render::AnimationTrack larm; larm.boneNameHash = LARM;
    larm.positionKeys = {{0.f, 5.f, 0.f, 0.f}, {1.f, 5.f, 0.f, 0.f}};

    auto clip = std::make_shared<render::AnimationClip>();
    clip->duration = 1.f;
    clip->tracks = {spine2, larm};

    auto mask = std::make_shared<render::BoneMask>();
    mask->defaultWeight = 0.f;
    mask->weights[SPINE2] = 0.85f;   // fractional (upper_body Spine2 row)
    mask->weights[LARM]   = 1.0f;    // binary

    render::AnimationBlender b;
    render::AnimationBlender::MixEntry e{clip, 1.f, 0x77};
    e.memberId = 0x401;
    e.mask = mask;
    b.setMix({e}, {0.f}, /*loop=*/true);

    render::PoseFrame frame;
    b.evaluateFrame(frame);

    float covSpine2 = -1.f, covLArm = -1.f, posSpine2 = -1.f;
    for (const auto& p : frame.bones) {
        if (p.boneNameHash == SPINE2) { covSpine2 = p.coverage; posSpine2 = p.px; }
        if (p.boneNameHash == LARM)   { covLArm = p.coverage; }
    }
    CHECK(std::fabs(covSpine2 - 0.85f) < 1e-4f);       // fractional weight preserved as coverage
    CHECK(std::fabs(covLArm  - 1.00f) < 1e-4f);        // binary mask -> full coverage
    CHECK(std::fabs(posSpine2 - 3.0f) < 1e-4f);        // pose VALUE still un-normalised-away (== clip)
}

TEST_CASE(blender_keeps_distinct_members_that_share_one_clip_and_mask) {
    constexpr uint64_t BONE = 0xA001;
    auto clip = std::make_shared<render::AnimationClip>();
    clip->duration = 1.f;
    clip->tracks = {{BONE, {{0.f, 12.f, 0.f, 0.f}}, {}}};
    auto mask = std::make_shared<render::BoneMask>();
    mask->weights[BONE] = 1.f;

    render::AnimationBlender b;
    b.setMix({{clip, 1.f, 0xC1, false, mask, 0x101},
              {clip, 0.f, 0xC1, false, mask, 0x102}},
             {0.f, 0.f}, true);
    render::PoseFrame out;
    b.evaluateFrame(out);
    CHECK(out.bones.size() == 1);
    CHECK(out.bones[0].boneNameHash == BONE);
}
