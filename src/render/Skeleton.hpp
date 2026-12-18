#ifndef PETROLENGINE_SKELETON_HPP
#define PETROLENGINE_SKELETON_HPP

#include <cstdint>
#include <cstring>
#include <vector>

namespace render {

// 4x4 matrix in ROW-MAJOR, ROW-VECTOR convention: a vertex is a
// row vector and is transformed as v' = v * M. Element (row r, col c) is at m[r*4+c];
// rows 0..2 are the basis axes and row 3 is the translation. This matches both
// Diligent::float4x4 memory layout (the palette is memcpy'd straight to the GPU
// constant buffer) and the shader's mul(float4(pos,1), bone) — see generic.slang.
struct Matrix4x4 {
    float m[16];

    static Matrix4x4 identity() {
        Matrix4x4 r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }

    // Row-vector product: returns A*B such that v*(A*B) == (v*A)*B.
    // (A*B)[i][j] = sum_k A[i][k] * B[k][j].
    static Matrix4x4 multiply(const Matrix4x4& a, const Matrix4x4& b) {
        Matrix4x4 r{};
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) {
                float sum = 0.f;
                for (int k = 0; k < 4; k++)
                    sum += a.m[i * 4 + k] * b.m[k * 4 + j];
                r.m[i * 4 + j] = sum;
            }
        return r;
    }

    // Build a rigid transform from basis axes (rows 0..2) and a translation (row 3).
    // Mirrors the way the renderer composes its per-mesh model matrix from a
    // quaternion's xAxis()/yAxis()/zAxis() + position, so bone matrices live in the
    // same space as rigid meshes.
    static Matrix4x4 fromAxes(float xx, float xy, float xz,
                              float yx, float yy, float yz,
                              float zx, float zy, float zz,
                              float px, float py, float pz) {
        Matrix4x4 r{};
        r.m[0] = xx; r.m[1] = xy; r.m[2] = xz; r.m[3] = 0.f;
        r.m[4] = yx; r.m[5] = yy; r.m[6] = yz; r.m[7] = 0.f;
        r.m[8] = zx; r.m[9] = zy; r.m[10]= zz; r.m[11]= 0.f;
        r.m[12]= px; r.m[13]= py; r.m[14]= pz; r.m[15]= 1.f;
        return r;
    }

    // General 4x4 inverse (cofactor method). Returns identity if singular.
    Matrix4x4 inverse() const {
        const float* a = m;
        Matrix4x4 out{};
        float* inv = out.m;

        inv[0]  =  a[5]*a[10]*a[15] - a[5]*a[11]*a[14] - a[9]*a[6]*a[15] + a[9]*a[7]*a[14] + a[13]*a[6]*a[11] - a[13]*a[7]*a[10];
        inv[4]  = -a[4]*a[10]*a[15] + a[4]*a[11]*a[14] + a[8]*a[6]*a[15] - a[8]*a[7]*a[14] - a[12]*a[6]*a[11] + a[12]*a[7]*a[10];
        inv[8]  =  a[4]*a[9]*a[15]  - a[4]*a[11]*a[13] - a[8]*a[5]*a[15] + a[8]*a[7]*a[13] + a[12]*a[5]*a[11] - a[12]*a[7]*a[9];
        inv[12] = -a[4]*a[9]*a[14]  + a[4]*a[10]*a[13] + a[8]*a[5]*a[14] - a[8]*a[6]*a[13] - a[12]*a[5]*a[10] + a[12]*a[6]*a[9];
        inv[1]  = -a[1]*a[10]*a[15] + a[1]*a[11]*a[14] + a[9]*a[2]*a[15] - a[9]*a[3]*a[14] - a[13]*a[2]*a[11] + a[13]*a[3]*a[10];
        inv[5]  =  a[0]*a[10]*a[15] - a[0]*a[11]*a[14] - a[8]*a[2]*a[15] + a[8]*a[3]*a[14] + a[12]*a[2]*a[11] - a[12]*a[3]*a[10];
        inv[9]  = -a[0]*a[9]*a[15]  + a[0]*a[11]*a[13] + a[8]*a[1]*a[15] - a[8]*a[3]*a[13] - a[12]*a[1]*a[11] + a[12]*a[3]*a[9];
        inv[13] =  a[0]*a[9]*a[14]  - a[0]*a[10]*a[13] - a[8]*a[1]*a[14] + a[8]*a[2]*a[13] + a[12]*a[1]*a[10] - a[12]*a[2]*a[9];
        inv[2]  =  a[1]*a[6]*a[15]  - a[1]*a[7]*a[14]  - a[5]*a[2]*a[15] + a[5]*a[3]*a[14] + a[13]*a[2]*a[7]  - a[13]*a[3]*a[6];
        inv[6]  = -a[0]*a[6]*a[15]  + a[0]*a[7]*a[14]  + a[4]*a[2]*a[15] - a[4]*a[3]*a[14] - a[12]*a[2]*a[7]  + a[12]*a[3]*a[6];
        inv[10] =  a[0]*a[5]*a[15]  - a[0]*a[7]*a[13]  - a[4]*a[1]*a[15] + a[4]*a[3]*a[13] + a[12]*a[1]*a[7]  - a[12]*a[3]*a[5];
        inv[14] = -a[0]*a[5]*a[14]  + a[0]*a[6]*a[13]  + a[4]*a[1]*a[14] - a[4]*a[2]*a[13] - a[12]*a[1]*a[6]  + a[12]*a[2]*a[5];
        inv[3]  = -a[1]*a[6]*a[11]  + a[1]*a[7]*a[10]  + a[5]*a[2]*a[11] - a[5]*a[3]*a[10] - a[9]*a[2]*a[7]   + a[9]*a[3]*a[6];
        inv[7]  =  a[0]*a[6]*a[11]  - a[0]*a[7]*a[10]  - a[4]*a[2]*a[11] + a[4]*a[3]*a[10] + a[8]*a[2]*a[7]   - a[8]*a[3]*a[6];
        inv[11] = -a[0]*a[5]*a[11]  + a[0]*a[7]*a[9]   + a[4]*a[1]*a[11] - a[4]*a[3]*a[9]  - a[8]*a[1]*a[7]   + a[8]*a[3]*a[5];
        inv[15] =  a[0]*a[5]*a[10]  - a[0]*a[6]*a[9]   - a[4]*a[1]*a[10] + a[4]*a[2]*a[9]  + a[8]*a[1]*a[6]   - a[8]*a[2]*a[5];

        float det = a[0]*inv[0] + a[1]*inv[4] + a[2]*inv[8] + a[3]*inv[12];
        if (det == 0.f) return identity();
        det = 1.0f / det;
        for (int i = 0; i < 16; i++) inv[i] *= det;
        return out;
    }

    void setTranslation(float x, float y, float z) {
        m[12] = x; m[13] = y; m[14] = z;
    }
};

struct Bone {
    int32_t parentIndex = -1;
    uint64_t nameHash = 0;
    float localTransform[16]{};
};

// SkinBones section (tag 0x65CC1825). On-disk layout:
//   uint32  rootObjectId          // section id of the skeleton's root SceneNode
//   uint32  count                 // number of bones
//   uint32  boneObjectIds[count]  // section ids of each bone's SceneNode node
//   float   inverseBindPose[count][16]  // model-space inverse bind matrix per bone
//   float   globalSkinTransform[16]     // post/root transform (usually identity)
// A geometry's per-vertex BlendIndices are local to its RenderAtom. boneMappings remaps those
// local indices into [0,count) when the atom's compact shader palette is built.
struct SkinBonesData {
    uint32_t rootObjectId = 0;
    std::vector<uint32_t> boneObjectIds;
    std::vector<Matrix4x4> inverseBindPoses;
    Matrix4x4 globalSkinTransform = Matrix4x4::identity();
    // dsl::Bones base: one bone-index list per RenderAtom. A vertex's BlendIndices are
    // LOCAL to its atom and remap through boneMappings[atom] → bone index in boneObjectIds.
    std::vector<std::vector<uint32_t>> boneMappings;
    float skinBlend = 1.0f;

    uint32_t boneCount() const { return static_cast<uint32_t>(boneObjectIds.size()); }
};

using SkinBoneMatrix = Matrix4x4;

// One compact palette per RenderAtom. Vertex blend
// indices remain local to that atom; every mapping entry selects one matrix from the global
// SkinBones palette. Malformed entries resolve to identity instead of sampling undefined GPU data.
inline std::vector<SkinBoneMatrix> atomSkinPalette(
    const std::vector<SkinBoneMatrix>& globalPalette,
    const std::vector<uint32_t>& mapping) {
    std::vector<SkinBoneMatrix> result;
    result.reserve(mapping.size());
    for (uint32_t globalIndex : mapping) {
        result.push_back(globalIndex < globalPalette.size()
                             ? globalPalette[globalIndex]
                             : Matrix4x4::identity());
    }
    return result;
}

// Reads and inverts the root SceneNode's live matrix on every palette build.
// This keeps the visible skin in the same frame as the live SceneNode locator graph.
inline Matrix4x4 rootRelativeSkin(const Matrix4x4& liveRootLocal,
                                  const Matrix4x4& globalSkinTransform) {
    return Matrix4x4::multiply(liveRootLocal.inverse(), globalSkinTransform);
}

// Palette entry for one bone: inverseBindPose * boneLocal * rootRelative, then blended toward
// identity by skinBlend (0 = bind pose, 1 = fully animated). `rootRelative` comes from
// rootRelativeSkin() above.
inline Matrix4x4 skinBoneMatrix(const Matrix4x4& inverseBindPose, const Matrix4x4& boneLocal,
                                const Matrix4x4& rootRelative, float skinBlend) {
    Matrix4x4 animated = Matrix4x4::multiply(
        Matrix4x4::multiply(inverseBindPose, boneLocal), rootRelative);
    if (skinBlend < 1.0f) {
        const Matrix4x4 id = Matrix4x4::identity();
        for (int i = 0; i < 16; i++)
            animated.m[i] = id.m[i] + (animated.m[i] - id.m[i]) * skinBlend;
    }
    return animated;
}

} // namespace render

#endif
