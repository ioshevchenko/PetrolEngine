#include "test_main.hpp"

#include "core/ModuleContext.hpp"
#include "core/Package/ResourceIdentity.hpp"
#include "render/DiligentRenderer.hpp"
#include "render/Mesh.hpp"
#include "render/Shader/ShaderCache.hpp"
#include "render/Shader/ShaderDesc.hpp"
#include "render/Shader/ShaderIdentity.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>

namespace {
using namespace render::shader;

class TestResolver final : public IShaderDescResolver {
public:
    explicit TestResolver(std::string tag, int priority) : m_tag(std::move(tag)), m_priority(priority) {}
    bool resolve(const ShaderDescQuery& query, MaterialShaderDesc& out) const override {
        if (query.shaderName != "test/query") return false;
        out.name = "test/result";
        out.rootId = "test";
        out.module = m_tag;
        out.legacy = false;
        out.hasInlineRenderStates = true;
        out.inlineRenderStates = RenderStateDesc{};
        out.renderStatePreset = std::to_string(m_priority);
        return true;
    }
    std::string m_tag;
    int m_priority = 0;
};

struct TempRoots {
    std::filesystem::path base;
    std::filesystem::path core;
    std::filesystem::path module;

    TempRoots() {
        base = std::filesystem::temp_directory_path() /
               ("petrol-shader-test-" + std::to_string(reinterpret_cast<uintptr_t>(this)));
        core = base / "core";
        module = base / "source";
        std::filesystem::create_directories(core / "engine");
        std::filesystem::create_directories(module);
    }
    ~TempRoots() {
        std::error_code ec;
        std::filesystem::remove_all(base, ec);
    }
    static void write(const std::filesystem::path& path, const std::string& text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
};
} // namespace

TEST_CASE(shader_desc_parses_valid_document_with_variants_and_inline_states) {
    constexpr std::string_view kJson = R"({
      "version": 1,
      "module": "source",
      "shaders": [
        {
          "name": "source/lightmapped",
          "module": "lightmapped.slang",
          "vertexEntry": "vertexMain",
          "fragmentEntry": "fragmentMain",
          "vertexLayout": "mesh",
          "renderStates": { "depth_enable": true, "depth_write": true, "cull_mode": "back" },
          "defines": ["BASE_DEFINE"],
          "variants": [
            { "when": ["TRANSLUCENT"], "renderStates": "transparent" },
            { "when": ["NO_CULL"], "renderStates": { "cull_mode": "none" } },
            { "when": ["ALPHA_TEST"], "defines": ["ALPHA_TEST"] }
          ],
          "textures": [
            { "slot": "diffuse_texture", "resource": "g_DiffuseTexture", "sampler": "aniso_wrap" },
            { "slot": "bump_normal_texture", "resource": "g_NormalTexture", "fallback": "flatNormal" },
            { "slot": "detail_texture", "resource": "g_DetailTexture", "sampler": "linear_wrap", "fallback": "black" }
          ],
          "materialParams": {
            "cbuffer": "PerMaterial",
            "register": "b2",
            "fields": [
              { "name": "alphaRef", "type": "float", "offset": 0, "default": 0.5 },
              { "name": "tint", "type": "vec3", "offset": 16, "default": [1.0, 0.5, 0.25] }
            ]
          }
        }
      ]
    })";
    std::vector<MaterialShaderDesc> out;
    std::string error;
    CHECK(parseShaderDescDocument(kJson, "source", out, &error));
    CHECK_EQ(out.size(), size_t(1));
    if (out.empty()) return;
    const auto& desc = out[0];
    CHECK_EQ(desc.name, std::string("source/lightmapped"));
    CHECK_EQ(desc.rootId, std::string("source"));
    CHECK_EQ(desc.module, std::string("lightmapped.slang"));
    CHECK_EQ(desc.vertexLayout, std::string("mesh"));
    CHECK(desc.hasInlineRenderStates);
    CHECK_EQ(desc.inlineRenderStates.cullMode, std::string("back"));
    CHECK_EQ(desc.defines.size(), size_t(1));
    CHECK_EQ(desc.variants.size(), size_t(3));
    if (desc.variants.size() == 3) {
        CHECK(desc.variants[0].renderStatesIsPreset);
        CHECK_EQ(desc.variants[0].renderStatePreset, std::string("transparent"));
        CHECK(desc.variants[1].renderStatePatch.cullMode.has_value());
        CHECK_EQ(*desc.variants[1].renderStatePatch.cullMode, std::string("none"));
        CHECK_EQ(desc.variants[2].defines.size(), size_t(1));
    }
    CHECK_EQ(desc.textures.size(), size_t(3));
    if (desc.textures.size() == 3) {
        CHECK(desc.textures[0].fallback == TextureFallback::White);
        CHECK_EQ(desc.textures[0].sampler, std::string("aniso_wrap"));
        CHECK(desc.textures[1].fallback == TextureFallback::FlatNormal);
        CHECK(desc.textures[2].fallback == TextureFallback::Black);
        CHECK_EQ(desc.textures[2].sampler, std::string("linear_wrap"));
    }
    CHECK(desc.materialParams.declared());
    CHECK_EQ(desc.materialParams.cbuffer, std::string("PerMaterial"));
    CHECK_EQ(desc.materialParams.fields.size(), size_t(2));
    CHECK_EQ(desc.materialParams.requiredSize(), uint32_t(28));
    if (desc.materialParams.fields.size() == 2) {
        CHECK_EQ(desc.materialParams.fields[0].offset, uint32_t(0));
        CHECK(desc.materialParams.fields[0].type == MaterialParamType::Float);
        CHECK_EQ(desc.materialParams.fields[1].defaultValue[1], 0.5f);
    }

    const auto defines = effectiveShaderDefines(desc, {"ALPHA_TEST"});
    CHECK_EQ(defines.size(), size_t(2));
    CHECK(std::find(defines.begin(), defines.end(), "BASE_DEFINE") != defines.end());
    CHECK(std::find(defines.begin(), defines.end(), "ALPHA_TEST") != defines.end());
    const auto states = resolveShaderRenderStates(desc, {"NO_CULL"}, nullptr);
    CHECK_EQ(states.cullMode, std::string("none"));
}

TEST_CASE(shader_desc_parses_mesh_ext_layout_and_vertex_strides_are_stable) {
    CHECK_EQ(sizeof(render::Mesh::Vertex), size_t(52));
    CHECK_EQ(sizeof(render::Mesh::ExtVertex), size_t(48));

    constexpr std::string_view kJson = R"({
      "version": 1,
      "module": "source",
      "shaders": [{
        "name": "source/lightmapped",
        "module": "lightmapped.slang",
        "vertexLayout": "mesh_ext"
      }]
    })";
    std::vector<MaterialShaderDesc> out;
    std::string error;
    CHECK(parseShaderDescDocument(kJson, "source", out, &error));
    CHECK_EQ(out.size(), size_t(1));
    if (!out.empty()) CHECK_EQ(out[0].vertexLayout, std::string("mesh_ext"));
}

TEST_CASE(shader_desc_parses_core_shaders_json) {
    const auto path = std::filesystem::path(PETROL_SOURCE_DIR) / "shaders" / "shaders.json";
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    CHECK(in.good());
    if (!in) return;
    const auto size = in.tellg();
    in.seekg(0);
    std::string json(static_cast<size_t>(size), '\0');
    in.read(json.data(), size);
    std::vector<MaterialShaderDesc> out;
    std::string error;
    CHECK(parseShaderDescDocument(json, "core", out, &error));
    bool hasStandard = false;
    for (const auto& desc : out) {
        if (desc.name == "engine/standard") {
            hasStandard = true;
            CHECK_EQ(desc.module, std::string("engine/standard.slang"));
            CHECK(desc.textures.size() == 1);
            if (!desc.textures.empty()) {
                CHECK_EQ(desc.textures[0].slot, std::string("diffuse_texture"));
                CHECK_EQ(desc.textures[0].resource, std::string("g_DiffuseTexture"));
            }
        }
    }
    CHECK(hasStandard);
}

TEST_CASE(shader_desc_rejects_duplicates_reserved_prefixes_unknown_fields_and_bad_enums) {
    constexpr std::string_view kValid = R"({
      "version": 1,
      "module": "source",
      "shaders": [{
        "name": "source/ok",
        "module": "ok.slang"
      }]
    })";
    std::vector<MaterialShaderDesc> out;
    std::string error;
    CHECK(parseShaderDescDocument(kValid, "source", out, &error));

    constexpr std::string_view kDuplicate = R"({
      "version": 1,
      "module": "source",
      "shaders": [
        { "name": "source/dup", "module": "a.slang" },
        { "name": "source/dup", "module": "b.slang" }
      ]
    })";
    CHECK(!parseShaderDescDocument(kDuplicate, "source", out, &error));
    CHECK(error.find("duplicate shader name") != std::string::npos);

    constexpr std::string_view kOverrideEngine = R"({
      "version": 1,
      "module": "source",
      "shaders": [{ "name": "engine/standard", "module": "evil.slang" }]
    })";
    CHECK(!parseShaderDescDocument(kOverrideEngine, "source", out, &error));
    CHECK(error.find("must not override engine/*") != std::string::npos);

    constexpr std::string_view kWrongPrefix = R"({
      "version": 1,
      "module": "source",
      "shaders": [{ "name": "other/thing", "module": "thing.slang" }]
    })";
    CHECK(!parseShaderDescDocument(kWrongPrefix, "source", out, &error));
    CHECK(error.find("source/*") != std::string::npos);

    constexpr std::string_view kUnknownField = R"({
      "version": 1,
      "module": "source",
      "shaders": [{ "name": "source/a", "module": "a.slang", "bogus": 1 }]
    })";
    CHECK(!parseShaderDescDocument(kUnknownField, "source", out, &error));
    CHECK(error.find("unknown field") != std::string::npos);

    constexpr std::string_view kBadEnum = R"({
      "version": 1,
      "module": "source",
      "shaders": [{
        "name": "source/a",
        "module": "a.slang",
        "renderStates": { "cull_mode": "sideways" }
      }]
    })";
    CHECK(!parseShaderDescDocument(kBadEnum, "source", out, &error));
    CHECK(error.find("invalid cull_mode") != std::string::npos);

    constexpr std::string_view kBadFallback = R"({
      "version": 1,
      "module": "source",
      "shaders": [{
        "name": "source/a",
        "module": "a.slang",
        "textures": [{ "slot": "diffuse_texture", "resource": "g_Tex", "fallback": "pink" }]
      }]
    })";
    CHECK(!parseShaderDescDocument(kBadFallback, "source", out, &error));
    CHECK(error.find("invalid texture fallback") != std::string::npos);

    constexpr std::string_view kBadParameterLayout = R"({
      "version": 1,
      "module": "source",
      "shaders": [{
        "name": "source/a",
        "module": "a.slang",
        "materialParams": {
          "cbuffer": "PerMaterial",
          "fields": [
            { "name": "a", "type": "vec3", "offset": 0 },
            { "name": "b", "type": "float", "offset": 4 }
          ]
        }
      }]
    })";
    CHECK(!parseShaderDescDocument(kBadParameterLayout, "source", out, &error));
    CHECK(error.find("overlap") != std::string::npos);
}

TEST_CASE(shader_desc_registry_rejects_cross_root_duplicates_and_core_prefix_rules) {
    ShaderDescRegistry registry;
    MaterialShaderDesc core;
    core.name = "engine/standard";
    core.rootId = "core";
    core.module = "engine/standard.slang";
    CHECK(registry.add(core));

    MaterialShaderDesc duplicate;
    duplicate.name = "engine/standard";
    duplicate.rootId = "source";
    duplicate.module = "standard.slang";
    std::string error;
    CHECK(!registry.add(duplicate, &error));

    MaterialShaderDesc module;
    module.name = "source/unlit";
    module.rootId = "source";
    module.module = "unlit.slang";
    CHECK(registry.add(module));
    CHECK(registry.find("source/unlit") != nullptr);
    CHECK(registry.find("engine/standard") != nullptr);
    CHECK_EQ(registry.count(), size_t(2));
}

TEST_CASE(shader_identity_covers_multiple_roots_and_defines) {
    TempRoots roots;
    TempRoots::write(roots.core / "engine" / "standard.slang", "// core v1\n");
    TempRoots::write(roots.core / "shaders.json", "{\"version\":1,\"shaders\":[]}\n");
    TempRoots::write(roots.module / "lightmapped.slang", "// module v1\n");

    const std::vector<ShaderRoot> rootList = {
        {"core", roots.core},
        {"source", roots.module},
    };
    const std::string fp1 = computeShaderSourceFingerprint(rootList);
    CHECK(!fp1.empty());

    const std::string fpSame = computeShaderSourceFingerprint(rootList);
    CHECK_EQ(fp1, fpSame);

    TempRoots::write(roots.module / "lightmapped.slang", "// module v2\n");
    const std::string fpChanged = computeShaderSourceFingerprint(rootList);
    CHECK(fp1 != fpChanged);

    TempRoots::write(roots.module / "extra.hpp", "// added\n");
    const std::string fpAdded = computeShaderSourceFingerprint(rootList);
    CHECK(fpChanged != fpAdded);

    const uint64_t baseKey = computeShaderCacheKey(fp1, "source", "lightmapped", "vertexMain",
                                                  0, 1, {{"TMaterial", "DiffuseMaterial"}}, {"A", "B"});
    const uint64_t sameDefines = computeShaderCacheKey(fp1, "source", "lightmapped", "vertexMain",
                                                       0, 1, {{"TMaterial", "DiffuseMaterial"}}, {"B", "A"});
    CHECK_EQ(baseKey, sameDefines);
    const uint64_t differentDefines = computeShaderCacheKey(fp1, "source", "lightmapped", "vertexMain",
                                                            0, 1, {{"TMaterial", "DiffuseMaterial"}}, {"A"});
    CHECK(baseKey != differentDefines);
    const uint64_t differentRoot = computeShaderCacheKey(fp1, "core", "lightmapped", "vertexMain",
                                                         0, 1, {{"TMaterial", "DiffuseMaterial"}}, {"A", "B"});
    CHECK(baseKey != differentRoot);
    const uint64_t differentFp = computeShaderCacheKey(fpChanged, "source", "lightmapped", "vertexMain",
                                                       0, 1, {{"TMaterial", "DiffuseMaterial"}}, {"A", "B"});
    CHECK(baseKey != differentFp);
}

TEST_CASE(shader_resolvers_respect_priority_and_owner_module_removal) {
    registerShaderDescResolver("test-low", std::make_shared<TestResolver>("low", 1), 1, "shader-test-owner");
    registerShaderDescResolver("test-high", std::make_shared<TestResolver>("high", 10), 10, "shader-test-owner");
    registerShaderDescResolver("test-other", std::make_shared<TestResolver>("other", 100), 100, "shader-test-other");

    ShaderDescQuery query;
    query.shaderName = "test/query";
    MaterialShaderDesc out;
    CHECK(resolveShaderDescFromResolvers(query, out));
    CHECK_EQ(out.module, std::string("other"));

    CHECK_EQ(removeShaderDescResolversForOwner("shader-test-other"), size_t(1));
    CHECK(resolveShaderDescFromResolvers(query, out));
    CHECK_EQ(out.module, std::string("high"));

    CHECK_EQ(removeShaderDescResolversForOwner("shader-test-owner"), size_t(2));
    CHECK(!resolveShaderDescFromResolvers(query, out));

    {
        core::InitializingModuleScope scope("auto-owner");
        registerShaderDescResolver("test-auto", std::make_shared<TestResolver>("auto", 1));
    }
    CHECK(resolveShaderDescFromResolvers(query, out));
    CHECK_EQ(out.module, std::string("auto"));
    CHECK_EQ(removeShaderDescResolversForOwner("auto-owner"), size_t(1));
    CHECK(!resolveShaderDescFromResolvers(query, out));
}

TEST_CASE(material_instance_key_uses_resolved_texture_identity_and_all_parameters) {
    using core::package::ResourceIdentity;
    const std::vector<std::pair<std::string, std::string>> textures = {
        {"diffuse_texture", "materials/brick/wall"},
    };
    auto identityFor = [](std::string mount, uint64_t generation) {
        ResourceIdentity identity;
        identity.mountId = std::move(mount);
        identity.generation = generation;
        identity.path = "materials/brick/wall";
        identity.pathHash = 0x1111;
        identity.extHash = 0x2222;
        return identity;
    };

    render::MaterialDrawData base;
    base.shader = "source/lightmapped";
    base.textures = &textures;
    const std::vector<std::pair<std::string, ResourceIdentity>> cstrikeSources = {
        {"diffuse_texture", identityFor("cstrike", 1)},
    };
    base.textureSources = &cstrikeSources;
    const std::string cstrikeKey = render::DiligentRenderer::materialInstanceKeyFor(base);
    CHECK(!cstrikeKey.empty());
    CHECK_EQ(cstrikeKey, render::DiligentRenderer::materialInstanceKeyFor(base));

    render::MaterialDrawData otherMount = base;
    const std::vector<std::pair<std::string, ResourceIdentity>> hl2Sources = {
        {"diffuse_texture", identityFor("hl2", 1)},
    };
    otherMount.textureSources = &hl2Sources;
    const std::string hl2Key = render::DiligentRenderer::materialInstanceKeyFor(otherMount);
    CHECK(hl2Key != cstrikeKey);

    // Remount generation changes the key even for the same mount id/path.
    render::MaterialDrawData remounted = base;
    const std::vector<std::pair<std::string, ResourceIdentity>> nextGenSources = {
        {"diffuse_texture", identityFor("cstrike", 2)},
    };
    remounted.textureSources = &nextGenSources;
    CHECK(render::DiligentRenderer::materialInstanceKeyFor(remounted) != cstrikeKey);

    // Existing non-texture parts of the key remain significant.
    {
        render::MaterialDrawData changed = base;
        changed.intensity = 2.0f;
        CHECK(render::DiligentRenderer::materialInstanceKeyFor(changed) != cstrikeKey);
    }
    {
        render::MaterialDrawData changed = base;
        changed.alphaRef = 0.25f;
        CHECK(render::DiligentRenderer::materialInstanceKeyFor(changed) != cstrikeKey);
    }
    {
        render::MaterialDrawData changed = base;
        CHECK(render::DiligentRenderer::materialInstanceKeyFor(changed, true) != cstrikeKey);
    }
    {
        render::MaterialDrawData changed = base;
        const std::vector<std::string> flags = {"ALPHA_TEST"};
        changed.flags = &flags;
        CHECK(render::DiligentRenderer::materialInstanceKeyFor(changed) != cstrikeKey);
    }
    {
        render::MaterialDrawData changed = base;
        const std::vector<core::MaterialParamValue> params = {
            core::MaterialParamValue{.name = "tint", .components = 3,
                                     .values = {1.f, 2.f, 3.f, 4.f}},
        };
        changed.params = &params;
        CHECK(render::DiligentRenderer::materialInstanceKeyFor(changed) != cstrikeKey);
    }
}
