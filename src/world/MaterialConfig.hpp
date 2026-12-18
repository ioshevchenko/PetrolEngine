#ifndef PETROLENGINE_MATERIALCONFIG_HPP
#define PETROLENGINE_MATERIALCONFIG_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/MaterialParam.hpp"
#include "render/Model/ModelAsset.hpp"

namespace core {
    // A material resolved through .object -> .material_config: the render_template
    // name hash (selects the Slang PSO) plus every texture slot it declares as
    // {slot name (the XML tag, e.g. "diffuse_texture"), resource path} pairs.
    struct ResolvedMaterial {
        uint64_t templateHash = 0;
        uint64_t nameHash = 0; // material slot name hash (from the .model Material chunk)
        std::string shader;    // explicit neutral shader id (e.g. "source/lightmapped"), or empty
        std::vector<std::string> flags;
        std::vector<core::MaterialParamValue> params;
        std::vector<std::pair<std::string, std::string>> textures;
        float intensity = 1.0f; // material <variable name="intensity"> (dims additive effects)
        float alphaRef = 0.5f;  // material <variable name="alpha_ref"> (alpha-test threshold)
        bool colorPass = true;  // false for shadow_caster_only templates
    };

    using ResolvedMaterialMap = std::unordered_map<uint64_t, ResolvedMaterial>;
    using MaterialConfigParser = std::function<ResolvedMaterialMap(uint64_t configPathHash)>;

    // Runtime-owned parser seam: core resolves materials without knowing the format.
    // Storage lives in PetrolEngine.dll so external modules and the shared Scene agree.
    MaterialConfigParser& materialConfigParser();
    void setMaterialConfigParser(MaterialConfigParser parser);
    ResolvedMaterialMap parseMaterialConfig(uint64_t configPathHash);

    // Resolve materials PER render atom. Each atom's materialId is an INDEX into the
    // section's MaterialGroup; the Material chunk's hashName keys the resolved config.
    // Returns one ResolvedMaterial per atom; atoms whose material isn't found get
    // templateHash=0 and are skipped by the renderer.
    inline std::vector<ResolvedMaterial> resolveAtomMaterials(
            const render::model::ModelAsset &model,
            const render::model::ModelSectionData &sec,
            const ResolvedMaterialMap &matByName) {
        std::vector<ResolvedMaterial> out;
        if (sec.renderAtoms.empty()) return out;

        const auto groupIt = model.materialGroups.find(sec.materialGroupId);
        const std::vector<uint32_t>* groupIds =
            groupIt != model.materialGroups.end() ? &groupIt->second.materialIds : nullptr;

        out.reserve(sec.renderAtoms.size());
        for (const auto &atom : sec.renderAtoms) {
            ResolvedMaterial rm;
            // A MaterialGroup entry of 0 is the format's explicit "no material" sentinel.
            if (groupIds && atom.materialId < groupIds->size() && (*groupIds)[atom.materialId] != 0) {
                const uint32_t matChunkId = (*groupIds)[atom.materialId];
                const auto mit = model.materials.find(matChunkId);
                if (mit != model.materials.end()) {
                    const uint64_t nameHash = mit->second.hashName;
                    rm.nameHash = nameHash;
                    if (const auto rit = matByName.find(nameHash); rit != matByName.end()) {
                        rm = rit->second;
                        rm.nameHash = nameHash;   // the config entry carries no name of its own
                    }
                    // else: no match in this config -> rm stays default (templateHash==0),
                    // the atom is skipped at draw time.
                }
            }
            out.push_back(std::move(rm));
        }
        return out;
    }
}

#endif
