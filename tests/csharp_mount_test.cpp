#include "core/Math/Hash64.hpp"
#include "core/Package/GameDiscovery.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "core/Package/MountManager.hpp"
#include "csharp/runtime/CSharpMount.hpp"
#include "csharp/runtime/CSharpResourceBridge.hpp"
#include "render/Model/ModelLoader.hpp"
#include "render/TextureAssetProvider.hpp"
#include "world/MaterialAssetProvider.hpp"
#include "world/PhysicsMetadata.hpp"
#include "world/Scene.hpp"
#include "world/SceneAssetLoader.hpp"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
    namespace fs = std::filesystem;

    void require(bool condition, std::string_view message) {
        if (!condition) throw std::runtime_error(std::string(message));
    }

    uint64_t hashText(std::string_view text) {
        return core::math::Hash64::hashString(std::string(text), 0);
    }

    struct Fixture {
        explicit Fixture(const fs::path& source)
            : root(fs::temp_directory_path() /
                   ("petrol-csharp-mount-" + std::to_string(std::random_device{}()))),
              mounts(root / "mounts"),
              game(root / "game"),
              sourceAssembly(source) {
            fs::create_directories(mounts);
            fs::create_directories(game);
            fs::copy_file(sourceAssembly, mounts / sourceAssembly.filename(),
                          fs::copy_options::overwrite_existing);
            std::ofstream discovery(game / "discovery.bin", std::ios::binary);
            const unsigned char bytes[] = {0x10, 0x20};
            discovery.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        }

        ~Fixture() {
            std::error_code error;
            fs::remove_all(root, error);
        }

        const fs::path root;
        const fs::path mounts;
        const fs::path game;
        const fs::path sourceAssembly;
    };

    struct Output {
        Output() : previous(std::cout.rdbuf(buffer.rdbuf())) {}
        ~Output() { std::cout.rdbuf(previous); }

        void expect(std::initializer_list<std::string_view> expected) {
            const auto output = buffer.str();
            std::istringstream lines(output);
            auto next = expected.begin();
            for (std::string line; std::getline(lines, line);) {
                if (!line.starts_with("[C#] ")) continue;
                if (next == expected.end() || *next != line)
                    throw std::runtime_error("Unexpected mount output:\n" + output);
                ++next;
            }
            if (next != expected.end()) throw std::runtime_error("Incomplete mount output:\n" + output);
            buffer.str({});
        }

        std::ostringstream buffer;
        std::streambuf* previous;
    };

    struct FixtureDiscoveryProvider final : core::package::GameDiscoveryProvider {
        explicit FixtureDiscoveryProvider(fs::path directory) : directory(std::move(directory)) {}

        std::vector<fs::path> discoverLibraryRoots(const fs::path&) const override { return {}; }

        std::optional<fs::path> findAppDirectory(uint32_t appId,
                                                 const std::vector<fs::path>&) const override {
            if (appId == 4242) return directory;
            return std::nullopt;
        }

        fs::path directory;
    };

    bool hasAsset(const std::shared_ptr<core::package::IPackageSource>& source,
                  std::string_view path, std::string_view ext) {
        return source && source->has(hashText(path), hashText(ext));
    }

    bool hasRef(const std::vector<core::package::AssetRef>& refs, std::string_view path, std::string_view ext) {
        for (const auto& ref : refs) {
            if (ref.path_hash == hashText(path) && ref.ext_hash == hashText(ext)) return true;
        }
        return false;
    }

    struct PhysicsMetadataProbe {
        std::vector<core::SceneAssetCollider> colliders;
        std::vector<core::SceneAssetConstraint> constraints;

        static void applyCollider(void* context, const GameObject&, uint32_t,
                                  const core::SceneAssetCollider& collider) {
            static_cast<PhysicsMetadataProbe*>(context)->colliders.push_back(collider);
        }

        static void addConstraint(void* context, const GameObject&,
                                  const core::SceneAssetConstraint& constraint) {
            static_cast<PhysicsMetadataProbe*>(context)->constraints.push_back(constraint);
        }

        void install() {
            world::PhysicsMetadataHooks hooks;
            hooks.applyCollider = &applyCollider;
            hooks.addConstraint = &addConstraint;
            world::physicsMetadata().install(hooks, this);
        }

        void uninstall() { world::physicsMetadata().uninstall(this); }
    };

    struct PhysicsMetadataProbeGuard {
        explicit PhysicsMetadataProbeGuard(PhysicsMetadataProbe& probe) : probe(probe) {
            probe.install();
        }
        ~PhysicsMetadataProbeGuard() { probe.uninstall(); }
        PhysicsMetadataProbe& probe;
    };
}

int main(int argc, char* argv[]) {
    try {
        require(argc == 3, "Expected the test mount assembly and runtime directory");
        const fs::path sourceAssembly = argv[1];
        const fs::path runtimeDirectory = argv[2];
        const Fixture fixture(sourceAssembly);
        Output output;

        auto provider = std::make_shared<FixtureDiscoveryProvider>(fixture.game);
        auto& providers = core::package::GameDiscoveryProviderRegistry::instance();
        providers.registerProvider("csharp-mount-fixture", provider);
        struct ProviderRemover {
            ~ProviderRemover() {
                core::package::GameDiscoveryProviderRegistry::instance()
                    .unregisterProvider("csharp-mount-fixture");
            }
        } providerRemover;
        (void)providerRemover;

        core::package::MountManager manager;
        core::package::GameMountRegistry registry(manager);
        auto& bridge = csharp::CSharpResourceBridge::instance();
        require(bridge.activeSourceCount() == 0 &&
                    core::SceneAssetLoaderRegistry::instance().findLoader(
                        csharp::CSharpResourceBridge::LoaderId) == nullptr,
                "C# resource bridge was active before any mount");

        const auto registered = csharp::registerCSharpMounts(registry, runtimeDirectory, fixture.mounts);
        require(registered == 1, "The managed fixture mount was not registered");
        output.expect({});

        auto listed = registry.listMounts();
        require(listed.size() == 1 && listed[0].id == "csharp-fixture" &&
                    listed[0].title == "C# Fixture Mount" && listed[0].steamAppId == 4242 &&
                    !listed[0].installed && !listed[0].mounted,
                "Managed mount metadata was not exposed before discovery");

        registry.discoverAll();
        output.expect({"[C#] mount initialized"});
        listed = registry.listMounts();
        require(listed[0].installed && !listed[0].mounted && listed[0].installDir == fixture.game &&
                    registry.isInstalled("csharp-fixture"),
                "Managed mount did not discover its installation directory");

        require(registry.enableMount("csharp-fixture", 7), "Could not enable the managed mount");
        output.expect({"[C#] mount mounted", "[C#] loaders 1/13/14"});
        auto mountSource = registry.sourceFor("csharp-fixture");
        auto source = std::static_pointer_cast<csharp::CSharpPackageSource>(mountSource);
        require(source != nullptr, "Enabled managed mount has no C# package source");
        require(registry.listMounts()[0].mounted, "Managed mount status did not become mounted");
        require(source->format() == core::package::PackageFormat::Composite,
                "Managed package source format is unexpected");
        require(bridge.activeSourceCount() == 1 &&
                    core::SceneAssetLoaderRegistry::instance().findLoader(
                        csharp::CSharpResourceBridge::LoaderId) != nullptr &&
                    core::SceneAssetLoaderRegistry::instance().loaders().size() >= 1,
                "C# resource bridge did not register its neutral scene-asset loader");
        require(source->exists(hashText("synthetic/fixture"), hashText("bin")) &&
                    hasAsset(source, "synthetic/fixture", "bin") &&
                    hasAsset(source, "discovered/from_directory", "bin"),
                "Registered managed assets are missing from the source index");
        require(!source->exists(hashText("missing"), hashText("bin")) &&
                    !source->has(hashText("synthetic/fixture"), hashText("model")) &&
                    !source->read(hashText("missing"), hashText("bin")) &&
                    !source->read(hashText("synthetic/fixture"), hashText("unit")),
                "Missing assets or extensions returned data");
        require(hasAsset(source, "lazy/fixture", "model"),
                "Lazy managed resource was not indexed");
        require(hasAsset(source, "built/visible_material", "material") &&
                    hasAsset(source, "built/model", "model") &&
                    hasAsset(source, "built/ext_model", "model") &&
                    hasAsset(source, "built/texture", "texture") &&
                    hasAsset(source, "built/material", "material") &&
                    hasAsset(source, "built/scene", "scene") &&
                    hasAsset(source, "built/unit", "scene"),
                "Built managed resources were not indexed");

        const auto binRefs = source->findByExtension(hashText("bin"));
        require(binRefs.size() == 2 &&
                    hasRef(binRefs, "synthetic/fixture", "bin") &&
                    hasRef(binRefs, "discovered/from_directory", "bin"),
                "findByExtension did not expose the managed asset catalog");
        const auto modelRefs = source->findByExtension(hashText("model"));
        require(modelRefs.size() == 6 &&
                    hasRef(modelRefs, "lazy/fixture", "model") &&
                    hasRef(modelRefs, "built/model", "model") &&
                    hasRef(modelRefs, "built/ext_model", "model") &&
                    hasRef(modelRefs, "built/model_missing", "model") &&
                    hasRef(modelRefs, "built/model_error", "model") &&
                    hasRef(modelRefs, "built/model_mismatch", "model"),
                "findByExtension did not expose the lazy and built managed resources");

        auto synthetic = source->read(hashText("synthetic/fixture"), hashText("bin"));
        require(synthetic && synthetic->size() == 3 &&
                    (*synthetic)[0] == 0x00 && (*synthetic)[1] == 0x42 && (*synthetic)[2] == 0xff,
                "Synthetic managed bytes were not copied or were mutated by C#");
        auto discovered = source->read(hashText("discovered/from_directory"), hashText("bin"));
        require(discovered && discovered->size() == 2 &&
                    (*discovered)[0] == 0x10 && (*discovered)[1] == 0x20,
                "Asset bytes read from the discovered fixture directory are incorrect");

        auto lazy = source->read(hashText("lazy/fixture"), hashText("model"));
        require(lazy && lazy->size() == 2 && (*lazy)[0] == 0x4c && (*lazy)[1] == 1,
                "Lazy managed resource loader did not run on the first read");
        auto lazyAgain = source->read(hashText("lazy/fixture"), hashText("model"));
        require(lazyAgain && lazyAgain->size() == 2 && (*lazyAgain)[0] == 0x4c && (*lazyAgain)[1] == 1,
                "Resolved lazy managed resource was not cached");

        // Built model round-trip and caching.
        auto builtModel = source->readResource(hashText("built/model"), hashText("model"));
        require(builtModel && builtModel->type == csharp::ResourceType::Model &&
                    builtModel->model.has_value(),
                "Built model resource did not resolve to a canonical ModelAsset");
        require(!source->read(hashText("built/model"), hashText("model")),
                "Built model resource was exposed as raw bytes");
        {
            const auto& model = *builtModel->model;
            const auto geometryIt = model.geometries.find(0);
            const auto topologyIt = model.topologies.find(0);
            const auto modelIt = model.models.find(0);
            const auto groupIt = model.materialGroups.find(0);
            require(geometryIt != model.geometries.end() && topologyIt != model.topologies.end() &&
                        modelIt != model.models.end() && groupIt != model.materialGroups.end(),
                    "Built model is missing canonical geometry/topology/section records");
            const auto& geometry = geometryIt->second;
            require(geometry.vertexCount == 4 && geometry.positions.size() == 4 &&
                        geometry.normals.size() == 4 && geometry.uvs.size() == 4 &&
                        geometry.binormals.size() == 4 && geometry.tangents.size() == 4 &&
                        geometry.blendIndices.size() == 4 && geometry.blendWeights.size() == 4 &&
                        geometry.hasBones,
                    "Built model vertex attributes did not round-trip");
            require(geometry.positions[0].x == -1.f && geometry.positions[1].y == -1.f &&
                        geometry.positions[2].z == 0.f && geometry.normals[0].z == -1.f &&
                        geometry.uvs[3].first == 0.f && geometry.uvs[3].second == 1.f,
                    "Built model vertex data was incorrect or mutated by C#");
            require(geometry.binormals[0].y == 1.f && geometry.binormals[2].y == -1.f &&
                        geometry.tangents[3].y == 1.f &&
                        geometry.blendIndices[2][0] == 1 &&
                        geometry.blendIndices[2][1] == 2 &&
                        geometry.blendIndices[3][1] == 3 &&
                        geometry.blendWeights[0][0] == 0.25f &&
                        geometry.blendWeights[0][1] == 0.75f &&
                        geometry.blendWeights[2][2] == 0.25f &&
                        geometry.blendWeights[3][1] == 0.4f,
                    "Built model advanced geometry channels did not round-trip");
            require(topologyIt->second.faces.size() == 2 &&
                        topologyIt->second.faces[0].a == 0 &&
                        topologyIt->second.faces[0].b == 1 &&
                        topologyIt->second.faces[0].c == 2 &&
                        topologyIt->second.faces[1].a == 0 &&
                        topologyIt->second.faces[1].b == 2 &&
                        topologyIt->second.faces[1].c == 3,
                    "Built model topology did not round-trip");
            const auto& section = modelIt->second;
            require(section.renderAtoms.size() == 2 &&
                        section.renderAtoms[0].triangleCount == 1 &&
                        section.renderAtoms[0].baseIndex == 0 &&
                        section.renderAtoms[0].materialId == 0 &&
                        section.renderAtoms[1].triangleCount == 1 &&
                        section.renderAtoms[1].baseIndex == 3 &&
                        section.renderAtoms[1].materialId == 1,
                    "Built model render atoms did not round-trip");
            require(groupIt->second.materialIds.size() == 2 &&
                        groupIt->second.materialIds[0] == 1 &&
                        groupIt->second.materialIds[1] == 2 &&
                        model.materials.at(1).hashName == hashText("paint") &&
                        model.materials.at(2).hashName == hashText("glass"),
                    "Built model material slots did not round-trip");
            require(model.objects.at(0).hashName == hashText("cube#1"),
                    "Built model name did not round-trip");
        }
        auto builtModelAgain = source->readResource(hashText("built/model"), hashText("model"));
        require(builtModelAgain && builtModelAgain->model &&
                    builtModelAgain->model->objects.at(0).hashName == hashText("cube#1"),
                "Built model resolution was not cached");

        // Built model with GEX1 + GEX2 (uv1, vertex colors, tangent/binormal).
        auto builtExtModel = source->readResource(hashText("built/ext_model"), hashText("model"));
        require(builtExtModel && builtExtModel->model &&
                    !builtExtModel->model->geometries.empty(),
                "Built extended model resource did not resolve");
        if (builtExtModel && builtExtModel->model && !builtExtModel->model->geometries.empty()) {
            const auto& geometry = builtExtModel->model->geometries.begin()->second;
            require(geometry.vertexCount == 3 && geometry.uv1.size() == 3 &&
                        geometry.colors.size() == 3 && geometry.tangents.size() == 3 &&
                        geometry.binormals.size() == 3,
                    "GEX2 vertex attributes did not round-trip");
            require(geometry.uv1[1][0] == 0.3f && geometry.uv1[1][1] == 0.4f &&
                        geometry.colors[1][0] == 0.2f && geometry.colors[1][3] == 0.8f &&
                        geometry.tangents[2].z == 1.f && geometry.binormals[1].z == 1.f,
                    "GEX2 vertex attribute values were incorrect");
        }

        // Built texture round-trip.
        auto builtTexture = source->readResource(hashText("built/texture"), hashText("texture"));
        require(builtTexture && builtTexture->type == csharp::ResourceType::Texture &&
                    builtTexture->texture.has_value(),
                "Built texture resource did not resolve");
        {
            const auto& texture = *builtTexture->texture;
            require(texture.width == 2 && texture.height == 1 && texture.format == "rgba8" &&
                        texture.pixels.size() == 8 && texture.pixels[0] == 10 &&
                        texture.pixels[3] == 255 && texture.pixels[4] == 40 &&
                        texture.pixels[7] == 128,
                    "Built texture pixels/dimensions did not round-trip");
        }

        // Built material round-trip.
        auto builtMaterial = source->readResource(hashText("built/material"), hashText("material"));
        require(builtMaterial && builtMaterial->type == csharp::ResourceType::Material &&
                    builtMaterial->material.has_value(),
                "Built material resource did not resolve");
        {
            const auto& material = *builtMaterial->material;
            require(material.name.s() == "paint" &&
                        material.templateHash == 0x1122334455667788ull &&
                        material.intensity == 2.5f && material.alphaRef == 0.75f &&
                        !material.colorPass && material.textures.size() == 1 &&
                        material.textures[0].first == "color" &&
                        material.textures[0].second == "textures/checker" &&
                        material.shader.empty() && material.flags.empty() &&
                        material.params.empty(),
                    "Legacy built material fields did not round-trip");
        }

        // Built scene round-trip.
        auto builtScene = source->readResource(hashText("built/scene"), hashText("scene"));
        require(builtScene && builtScene->type == csharp::ResourceType::Scene &&
                    builtScene->scene.has_value(),
                "Built scene resource did not resolve to a canonical SceneAsset");
        {
            const auto& scene = *builtScene->scene;
            require(scene.kind == core::SceneAssetKind::Scene &&
                        scene.sourcePath == "scenes/fixture" && scene.materials.size() == 1 &&
                        scene.materials[0].name.s() == "paint" &&
                        scene.materials[0].intensity == 1.5f &&
                        scene.materials[0].textures.size() == 1 &&
                        scene.materials[0].textures[0].second == "textures/checker",
                    "Built scene material metadata did not round-trip");
            require(scene.materialGroups.size() == 1 &&
                        scene.materialGroups[0].name.s() == "visible" &&
                        !scene.materialGroups[0].enabled &&
                        scene.materialGroups[0].nodes.size() == 1 &&
                        scene.materialGroups[0].nodes[0].s() == "mesh_node",
                    "Built scene material groups did not round-trip");
            require(scene.entities.size() == 1, "Built scene entity count is incorrect");
            const auto& entity = scene.entities[0];
            require(entity.id.s() == "prop" && entity.sourcePath == "units/prop" &&
                        entity.position.x == 1.f && entity.position.y == 2.f &&
                        entity.position.z == 3.f && entity.rotation.z == 0.7071068f &&
                        entity.slot == 4 && entity.hasGraphics &&
                        !entity.hasCharacterExtension && !entity.visualSuppressed &&
                        entity.root.position.x == 0.5f,
                    "Built scene entity fields did not round-trip");
            require(entity.animationStateMachine == "anims/prop_state_machine" &&
                        entity.animationDef == "anims/prop_animation_def" &&
                        entity.orientationNode == "orientation_node" &&
                        entity.sequenceManagerResource == "sequences/prop.seq" &&
                        entity.materialConfigResource == "materials/prop.cfg",
                    "Built scene entity metadata strings did not round-trip");
            require(entity.nodes.size() == 5 &&
                        entity.nodes[0].name.s() == "root" &&
                        entity.nodes[0].parentIndex == -1 &&
                        entity.nodes[0].local.position.x == 1.f &&
                        entity.nodes[0].visible &&
                        entity.nodes[1].name.s() == "mesh_node" &&
                        entity.nodes[1].parentIndex == 0 &&
                        entity.nodes[1].local.position.y == 0.5f &&
                        entity.nodes[1].local.scale.x == 2.f &&
                        entity.nodes[1].shadowCaster && entity.nodes[1].lodGroup == 2 &&
                        entity.nodes[1].lodIndex == 1 && entity.nodes[1].maxDistance == 25.f &&
                        entity.nodes[2].name.s() == "orientation_node" &&
                        entity.nodes[2].parentIndex == 1 &&
                        entity.nodes[2].local.position.x == -1.f &&
                        entity.nodes[3].name.s() == "bone_hips" &&
                        entity.nodes[3].parentIndex == 1 &&
                        entity.nodes[4].name.s() == "bone_spine" &&
                        entity.nodes[4].parentIndex == 3 &&
                        entity.nodes[4].local.position.y == 0.5f,
                    "Built scene nodes did not round-trip");
            require(entity.meshes.size() == 1, "Built scene mesh count is incorrect");
            const auto& mesh = entity.meshes[0];
            require(mesh.node.s() == "mesh_node" && mesh.resource == "built/model" &&
                        mesh.sectionIndex == 2 && mesh.geometry.vertexCount == 3 &&
                        mesh.geometry.positions.size() == 3 &&
                        mesh.geometry.positions[1].x == 1.f &&
                        mesh.geometry.normals.size() == 3 && mesh.geometry.uvs.size() == 3 &&
                        mesh.geometry.binormals.size() == 3 &&
                        mesh.geometry.binormals[2].y == -1.f &&
                        mesh.geometry.tangents.size() == 3 &&
                        mesh.geometry.tangents[1].y == 1.f &&
                        mesh.geometry.blendIndices.size() == 3 &&
                        mesh.geometry.blendIndices[0][1] == 1 &&
                        mesh.geometry.blendWeights.size() == 3 &&
                        mesh.geometry.blendWeights[2][1] == 0.75f &&
                        mesh.geometry.hasBones &&
                        mesh.topology.faces.size() == 1 &&
                        mesh.topology.faces[0].a == 0 &&
                        mesh.topology.faces[0].b == 1 &&
                        mesh.topology.faces[0].c == 2 &&
                        mesh.local.position.z == 0.5f && mesh.enabled && mesh.linkNode &&
                        mesh.shadowCaster && mesh.lodGroup == 1 && mesh.lodIndex == 0 &&
                        mesh.maxDistance == 12.f,
                    "Built scene mesh fields/geometry did not round-trip");
            require(mesh.renderAtoms.size() == 1 &&
                        mesh.renderAtoms[0].baseVertex == 0 &&
                        mesh.renderAtoms[0].triangleCount == 1 &&
                        mesh.renderAtoms[0].baseIndex == 0 &&
                        mesh.renderAtoms[0].geometrySliceLength == 3 &&
                        mesh.renderAtoms[0].materialId == 0,
                    "Built scene mesh explicit render atoms did not round-trip");
            require(mesh.atomMaterials.size() == 1 &&
                        mesh.atomMaterials[0].name.s() == "paint" &&
                        mesh.atomMaterials[0].templateHash == 0x0102030405060708ull &&
                        mesh.atomMaterials[0].intensity == 1.5f &&
                        mesh.atomMaterials[0].alphaRef == 0.25f &&
                        mesh.atomMaterials[0].colorPass &&
                        mesh.atomMaterials[0].shader == "source/lightmapped" &&
                        mesh.atomMaterials[0].flags.size() == 2 &&
                        mesh.atomMaterials[0].flags[0] == "ALPHA_TEST" &&
                        mesh.atomMaterials[0].flags[1] == "NO_CULL" &&
                        mesh.atomMaterials[0].params.size() == 4 &&
                        mesh.atomMaterials[0].params[0].name == "alphaRef" &&
                        mesh.atomMaterials[0].params[0].components == 1 &&
                        mesh.atomMaterials[0].params[0].values[0] == 0.25f &&
                        mesh.atomMaterials[0].params[1].name == "offset" &&
                        mesh.atomMaterials[0].params[1].components == 2 &&
                        mesh.atomMaterials[0].params[1].values[0] == 1.f &&
                        mesh.atomMaterials[0].params[1].values[1] == 2.f &&
                        mesh.atomMaterials[0].params[2].name == "tint" &&
                        mesh.atomMaterials[0].params[2].components == 3 &&
                        mesh.atomMaterials[0].params[2].values[1] == 0.75f &&
                        mesh.atomMaterials[0].params[3].name == "color" &&
                        mesh.atomMaterials[0].params[3].components == 4 &&
                        mesh.atomMaterials[0].params[3].values[3] == 0.4f &&
                        mesh.atomMaterials[0].textures[0].second == "textures/checker",
                    "Built scene mesh atom materials (including MAT2) did not round-trip");
            require(entity.lights.size() == 1 &&
                        entity.lights[0].node.s() == "mesh_node" &&
                        entity.lights[0].kind == core::SceneAssetLightKind::Spot &&
                        entity.lights[0].enabled && entity.lights[0].color.x == 0.25f &&
                        entity.lights[0].color.y == 0.5f && entity.lights[0].color.z == 0.75f &&
                        entity.lights[0].multiplier == 3.f &&
                        entity.lights[0].nearRange == 1.f &&
                        entity.lights[0].farRange == 50.f &&
                        entity.lights[0].spotAngleStartDeg == 10.f &&
                        entity.lights[0].spotAngleEndDeg == 30.f &&
                        !entity.lights[0].specular && entity.lights[0].shadowCaster,
                    "Built scene lights did not round-trip");
            require(entity.colliders.size() == 1 &&
                        entity.colliders[0].name.s() == "body" &&
                        entity.colliders[0].attachNode.s() == "root" &&
                        entity.colliders[0].hasAttachNode &&
                        entity.colliders[0].templateName == "prop_body" &&
                        entity.colliders[0].collisionClass == "rigid" &&
                        entity.colliders[0].collisionGroup == 2 &&
                        entity.colliders[0].collidesWithMask == 0x12345678u &&
                        entity.colliders[0].hasCollisionGroups &&
                        entity.colliders[0].enabled && entity.colliders[0].dynamic &&
                        entity.colliders[0].editorOnly &&
                        !entity.colliders[0].collidesWithMover &&
                        entity.colliders[0].rayTypes.size() == 1 &&
                        entity.colliders[0].rayTypes[0] == 0xabcul &&
                        entity.colliders[0].removedRayTypes.size() == 1 &&
                        entity.colliders[0].removedRayTypes[0] == 0xdeful &&
                        entity.colliders[0].friction == 0.8f &&
                        entity.colliders[0].restitution == 0.2f &&
                        entity.colliders[0].linearDamping == 0.15f &&
                        entity.colliders[0].angularDamping == 0.35f &&
                        entity.colliders[0].givesStandingVelocity &&
                        entity.colliders[0].takesMoverForce &&
                        entity.colliders[0].sweep && entity.colliders[0].twoSided &&
                        !entity.colliders[0].collidesWithWheels &&
                        entity.colliders[0].getStandingWeight &&
                        entity.colliders[0].minorBody && entity.colliders[0].findable &&
                        entity.colliders[0].editable && entity.colliders[0].collidesWithCloth &&
                        entity.colliders[0].hardware && !entity.colliders[0].synchronized &&
                        entity.colliders[0].collisionScriptFilter == 7 &&
                        entity.colliders[0].collisionScriptQuietTime == 0.125f &&
                        entity.colliders[0].windCoefficient == 1.25f &&
                        entity.colliders[0].waterDensity == 0.5f &&
                        entity.colliders[0].shapes.size() == 3 &&
                        entity.colliders[0].shapes[0].shape ==
                            core::SceneAssetColliderShape::Box &&
                        entity.colliders[0].shapes[0].geometryNode.s() == "mesh_node" &&
                        entity.colliders[0].shapes[0].center.y == 0.25f &&
                        entity.colliders[0].shapes[0].halfExtents.z == 1.f &&
                        entity.colliders[0].shapes[0].radius == 0.125f &&
                        entity.colliders[0].shapes[0].halfHeight == 0.25f &&
                        entity.colliders[0].shapes[0].mass == 4.f &&
                        entity.colliders[0].shapes[1].shape ==
                            core::SceneAssetColliderShape::TriangleMesh &&
                        entity.colliders[0].shapes[1].geometryNode.s() == "mesh_node" &&
                        entity.colliders[0].shapes[1].center.y == 0.125f &&
                        entity.colliders[0].shapes[1].geometryScale.x == 2.f &&
                        entity.colliders[0].shapes[1].mass == 2.5f &&
                        entity.colliders[0].shapes[1].geometry.vertexCount == 3 &&
                        entity.colliders[0].shapes[1].geometry.positions.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.positions[1].x == 1.f &&
                        entity.colliders[0].shapes[1].geometry.normals.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.uvs.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.binormals.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.binormals[2].y == -1.f &&
                        entity.colliders[0].shapes[1].geometry.tangents.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.tangents[1].y == 1.f &&
                        entity.colliders[0].shapes[1].geometry.blendIndices.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.blendIndices[0][1] == 1 &&
                        entity.colliders[0].shapes[1].geometry.blendWeights.size() == 3 &&
                        entity.colliders[0].shapes[1].geometry.blendWeights[2][1] == 0.75f &&
                        entity.colliders[0].shapes[1].geometry.hasBones &&
                        entity.colliders[0].shapes[1].topology.faces.size() == 1 &&
                        entity.colliders[0].shapes[1].topology.faces[0].a == 0 &&
                        entity.colliders[0].shapes[1].topology.faces[0].b == 1 &&
                        entity.colliders[0].shapes[1].topology.faces[0].c == 2 &&
                        entity.colliders[0].shapes[2].shape ==
                            core::SceneAssetColliderShape::ConvexHull &&
                        entity.colliders[0].shapes[2].geometryNode.s() == "root" &&
                        entity.colliders[0].shapes[2].center.z == 0.75f &&
                        entity.colliders[0].shapes[2].geometryScale.x == 1.5f &&
                        entity.colliders[0].shapes[2].mass == 1.5f &&
                        entity.colliders[0].shapes[2].geometry.vertexCount == 4 &&
                        entity.colliders[0].shapes[2].geometry.positions.size() == 4 &&
                        entity.colliders[0].shapes[2].geometry.positions[3].z == 1.f &&
                        !entity.colliders[0].shapes[2].geometry.hasBones &&
                        entity.colliders[0].shapes[2].geometry.binormals.empty() &&
                        entity.colliders[0].shapes[2].geometry.tangents.empty() &&
                        entity.colliders[0].shapes[2].topology.faces.size() == 2 &&
                        entity.colliders[0].shapes[2].topology.faces[1].a == 0 &&
                        entity.colliders[0].shapes[2].topology.faces[1].b == 2 &&
                        entity.colliders[0].shapes[2].topology.faces[1].c == 3,
                    "Built scene colliders did not round-trip");
            require(entity.skeletonBones.size() == 2 &&
                        entity.skeletonBones[0].name.s() == "bone_hips" &&
                        entity.skeletonBones[0].parentIndex == -1 &&
                        entity.skeletonBones[0].localTransform[13] == 0.25f &&
                        entity.skeletonBones[0].localTransform[15] == 1.f &&
                        entity.skeletonBones[1].name.s() == "bone_spine" &&
                        entity.skeletonBones[1].parentIndex == 0 &&
                        entity.skeletonBones[1].localTransform[13] == 0.5f,
                    "Built scene skeleton bones did not round-trip");
            require(entity.graphicGroups.size() == 2 &&
                        entity.graphicGroups[0].name.s() == "alternate_body" &&
                        !entity.graphicGroups[0].enabled &&
                        entity.graphicGroups[0].nodes.size() == 2 &&
                        entity.graphicGroups[0].nodes[0].s() == "mesh_node" &&
                        entity.graphicGroups[0].nodes[1].s() == "bone_hips" &&
                        entity.graphicGroups[1].name.s() == "visible_parts" &&
                        entity.graphicGroups[1].enabled &&
                        entity.graphicGroups[1].nodes.size() == 1 &&
                        entity.graphicGroups[1].nodes[0].s() == "bone_spine",
                    "Built scene graphic groups did not round-trip");
            require(entity.animationGroups.size() == 1 &&
                        entity.animationGroups[0].name.s() == "door_swing" &&
                        entity.animationGroups[0].nodes.size() == 1 &&
                        entity.animationGroups[0].nodes[0].s() == "mesh_node",
                    "Built scene animation groups did not round-trip");
            require(entity.objectAnimations.size() == 1 &&
                        entity.objectAnimations[0].node.s() == "mesh_node",
                    "Built scene object animation did not round-trip");
            {
                const auto& animation = entity.objectAnimations[0];
                const auto& position = animation.position;
                const auto& rotation = animation.rotation;
                require(position.boneNameHash == 0x1122334455667788ull &&
                            position.targetName == "mesh_node.position" &&
                            position.interpolation == animation::Interpolation::Linear &&
                            position.startTime == 0.f && position.duration == 1.25f &&
                            position.loop && position.enabled &&
                            position.positionKeys.size() == 2 &&
                            position.positionKeys[0].time == 0.f &&
                            position.positionKeys[0].y == 0.5f &&
                            position.positionKeys[1].time == 1.f &&
                            position.positionKeys[1].y == 1.5f &&
                            position.scaleKeys.size() == 2 &&
                            position.scaleKeys[0].time == 0.25f &&
                            position.scaleKeys[0].x == 1.f &&
                            position.scaleKeys[1].time == 0.75f &&
                            position.scaleKeys[1].z == 2.f &&
                            rotation.boneNameHash == 0x8877665544332211ull &&
                            rotation.targetName == "mesh_node.rotation" &&
                            rotation.interpolation == animation::Interpolation::CubicHermite &&
                            rotation.startTime == 0.25f && rotation.duration == 1.5f &&
                            !rotation.loop && rotation.enabled &&
                            rotation.rotationKeys.size() == 2 &&
                            rotation.rotationKeys[0].time == 0.f &&
                            rotation.rotationKeys[0].w == 1.f &&
                            rotation.rotationKeys[1].time == 1.f &&
                            rotation.rotationKeys[1].z == 0.7071068f &&
                            rotation.rotationKeys[1].w == 0.7071068f &&
                            rotation.positionKeys.empty() && rotation.scaleKeys.empty(),
                        "Built scene object animation track fields did not round-trip");
            }
            require(entity.constraints.size() == 2 &&
                        entity.constraints[0].name.s() == "door_hinge" &&
                        entity.constraints[0].type == "limited_hinge" &&
                        entity.constraints[0].bodyA == "body" &&
                        entity.constraints[0].bodyB == "body_b_ref" &&
                        entity.constraints[0].pivotNode.s() == "root" &&
                        entity.constraints[0].twistAxisNode.s() == "mesh_node" &&
                        entity.constraints[0].twistAxisKind == 2 &&
                        entity.constraints[0].planeAxisNode.s() == "root" &&
                        entity.constraints[0].planeAxisKind == 1 &&
                        entity.constraints[0].twistMin == -45.f &&
                        entity.constraints[0].twistMax == 60.f &&
                        entity.constraints[0].coneY == 10.f &&
                        entity.constraints[0].coneZ == 20.f &&
                        entity.constraints[0].minAngle == -30.f &&
                        entity.constraints[0].maxAngle == 45.f &&
                        entity.constraints[0].minRestitution == 0.1f &&
                        entity.constraints[0].maxRestitution == 0.9f &&
                        entity.constraints[0].damping == 2.5f &&
                        entity.constraints[0].springConstant == 15.5f &&
                        entity.constraints[0].twistFreedom == 0.25f &&
                        entity.constraints[0].coneFreedom == 0.5f &&
                        entity.constraints[0].projection == 0.125f &&
                        entity.constraints[0].enabled &&
                        entity.constraints[1].name.s() == "static_anchor" &&
                        entity.constraints[1].type == "fixed" &&
                        entity.constraints[1].bodyA.empty() &&
                        entity.constraints[1].bodyB == "body" &&
                        entity.constraints[1].pivotNode.s() == "root" &&
                        entity.constraints[1].twistAxisNode.raw_hash() == 0 &&
                        entity.constraints[1].planeAxisNode.raw_hash() == 0 &&
                        !entity.constraints[1].enabled,
                    "Built scene constraints did not round-trip");
            require(mesh.skin.active && mesh.skin.rootBoneNode.s() == "bone_hips" &&
                        mesh.skin.boneNodes.size() == 2 &&
                        mesh.skin.boneNodes[0].s() == "bone_hips" &&
                        mesh.skin.boneNodes[1].s() == "bone_spine" &&
                        mesh.skin.inverseBindPoses.size() == 2 &&
                        mesh.skin.inverseBindPoses[0][0] == 1.f &&
                        mesh.skin.inverseBindPoses[1][12] == 3.f &&
                        mesh.skin.inverseBindPoses[1][13] == 4.f &&
                        mesh.skin.inverseBindPoses[1][14] == 5.f &&
                        mesh.skin.globalSkinTransform[13] == 0.5f &&
                        mesh.skin.boneMappings.size() == 2 &&
                        mesh.skin.boneMappings[0].size() == 2 &&
                        mesh.skin.boneMappings[0][0] == 1 &&
                        mesh.skin.boneMappings[0][1] == 0 &&
                        mesh.skin.boneMappings[1][0] == 0 &&
                        mesh.skin.boneMappings[1][1] == 1 &&
                        mesh.skin.skinBlend == 0.75f,
                    "Built scene mesh skinning did not round-trip");
        }

        // Neutral bridge resolves canonical resources from active C# mounts.
        auto bridgedResource = bridge.resolve("built/model", csharp::ResourceType::Model);
        require(bridgedResource && bridgedResource->type == csharp::ResourceType::Model &&
                    bridgedResource->model.has_value(),
                "Bridge did not resolve the built model resource");
        auto bridgedModel = bridge.resolveModel("built/model");
        require(bridgedModel && bridgedModel->objects.at(0).hashName == hashText("cube#1") &&
                    bridgedModel->geometries.at(0).positions[0].x == -1.f &&
                    bridgedModel->geometries.at(0).binormals.size() == 4 &&
                    bridgedModel->geometries.at(0).binormals[2].y == -1.f &&
                    bridgedModel->geometries.at(0).tangents.size() == 4 &&
                    bridgedModel->geometries.at(0).blendIndices.size() == 4 &&
                    bridgedModel->geometries.at(0).blendIndices[2][1] == 2 &&
                    bridgedModel->geometries.at(0).blendWeights.size() == 4 &&
                    bridgedModel->geometries.at(0).blendWeights[0][1] == 0.75f &&
                    bridgedModel->geometries.at(0).hasBones &&
                    bridgedModel->materials.at(1).hashName == hashText("paint"),
                "Bridge model asset did not match the C# built payload");
        bridgedModel->objects.at(0).hashName = hashText("mutated");
        auto bridgedModelAgain = bridge.resolveModel("built/model");
        require(bridgedModelAgain && bridgedModelAgain->objects.at(0).hashName == hashText("cube#1"),
                "Bridge model result shared mutable cache storage");
        auto bridgedMaterial = bridge.resolveMaterial("built/material");
        require(bridgedMaterial && bridgedMaterial->name.s() == "paint" &&
                    bridgedMaterial->templateHash == 0x1122334455667788ull &&
                    bridgedMaterial->intensity == 2.5f && bridgedMaterial->alphaRef == 0.75f &&
                    !bridgedMaterial->colorPass && bridgedMaterial->textures.size() == 1 &&
                    bridgedMaterial->textures[0].second == "textures/checker",
                "Bridge material asset did not match the C# built payload");
        bridgedMaterial->intensity = 99.f;
        auto bridgedMaterialAgain = bridge.resolveMaterial("built/material");
        require(bridgedMaterialAgain && bridgedMaterialAgain->intensity == 2.5f,
                "Bridge material result shared mutable cache storage");
        auto bridgedTexture = bridge.resolveTexture("built/texture");
        require(bridgedTexture && bridgedTexture->width == 2 && bridgedTexture->height == 1 &&
                    bridgedTexture->format == "rgba8" && bridgedTexture->pixels.size() == 8 &&
                    bridgedTexture->pixels[0] == 10 && bridgedTexture->pixels[7] == 128,
                "Bridge texture payload did not match the C# built CPU bytes");
        const uint64_t initialProviderEpoch = render::textureAssetProviderGeneration();
        auto providerTexture = render::resolveTextureAsset("built/texture", "texture");
        require(providerTexture && providerTexture->width == 2 && providerTexture->height == 1 &&
                    providerTexture->format == "rgba8" && providerTexture->pixels.size() == 8 &&
                    providerTexture->pixels[0] == 10 && providerTexture->pixels[7] == 128 &&
                    providerTexture->generation == initialProviderEpoch,
                "Neutral GPU texture provider did not resolve the built C# texture");
        providerTexture->pixels[0] = 250;
        auto providerTextureAgain = render::resolveTextureAsset("built/texture");
        require(providerTextureAgain && providerTextureAgain->pixels[0] == 10 &&
                    !render::resolveTextureAsset("built/texture_missing") &&
                    !render::resolveTextureAsset("built/texture_error") &&
                    !render::resolveTextureAsset("built/texture_mismatch") &&
                    !render::resolveTextureAsset("missing/texture"),
                "Neutral texture provider lost copy isolation or resolved invalid entries");
        auto bridgedScene = bridge.resolveScene("built/scene");
        require(bridgedScene && bridgedScene->kind == core::SceneAssetKind::Scene &&
                    bridgedScene->sourcePath == "scenes/fixture" &&
                    bridgedScene->entities.size() == 1 &&
                    bridgedScene->entities[0].id.s() == "prop" &&
                    bridgedScene->materials.size() == 1 &&
                    bridgedScene->materials[0].intensity == 1.5f &&
                    bridgedScene->entities[0].meshes.size() == 1 &&
                    bridgedScene->entities[0].meshes[0].atomMaterials.size() == 1,
                "Bridge scene descriptor did not match the C# built payload");

        // Explicit mount:// URIs select the concrete C# mount and never fall back to
        // another source. Resolved identity carries the real mount id/generation.
        {
            auto explicitResolved = bridge.resolveWithSource(
                "mount://csharp-fixture/built/model", "model", csharp::ResourceType::Model);
            require(explicitResolved && explicitResolved->resource.model &&
                        explicitResolved->identity.mountId == "csharp-fixture" &&
                        explicitResolved->identity.generation != 0 &&
                        explicitResolved->identity.canonicalUri() ==
                            "mount://csharp-fixture/built/model",
                    "Explicit C# mount URI did not resolve the actual source identity");
            require(!bridge.resolveModel("mount://unknown/built/model", "model") &&
                        !bridge.resolveModel("mount://csharp-fixture/built/model_missing", "model") &&
                        !bridge.resolve("mount://csharp-fixture//../built/model",
                                        csharp::ResourceType::Model),
                    "Explicit C# mount URI fell back or accepted an invalid/missing resource");
            auto explicitScene = bridge.resolveScene("mount://csharp-fixture/built/scene");
            require(explicitScene && explicitScene->resolvedSource.mountId == "csharp-fixture" &&
                        explicitScene->resolvedSource.generation != 0,
                    "Explicit scene URI did not carry its actual source identity");
            core::Scene explicitSceneInstance;
            explicitSceneInstance.load("mount://csharp-fixture/built/scene", false);
            require(explicitSceneInstance.getUnits().size() == 1 &&
                        explicitSceneInstance.getUnits().front()->getName().s() == "prop",
                    "Scene::load did not accept an explicit mount:// scene URI");
        }

        // Scene::load consumes the bridge through the neutral SceneAssetLoaderRegistry.
        {
            PhysicsMetadataProbe probe;
            PhysicsMetadataProbeGuard probeGuard(probe);
            core::Scene scene;
            scene.load("built/scene", false);
            const auto& units = scene.getUnits();
            require(units.size() == 1,
                    "Built C# scene did not apply through the neutral scene-asset loader");
            const auto& applied = *units.front();
            auto& appliedMut = *units.front();
            require(applied.getName().s() == "prop" &&
                        applied.getPosition().x == 1.f && applied.getPosition().y == 2.f &&
                        applied.getPosition().z == 3.f && applied.lights().size() == 1 &&
                        applied.children().size() == 1 &&
                        applied.children().front()->children().size() == 1 &&
                        scene.getObject(core::Idstring("mesh_node")) != nullptr &&
                        appliedMut.getMeshes().size() == 1 &&
                        appliedMut.getMeshes().front().mesh.indexCount() == 3 &&
                        appliedMut.getMeshes().front().mesh.isSkinned() &&
                        appliedMut.getMeshes().front().boundsMin.x == 0.f &&
                        appliedMut.getMeshes().front().boundsMin.y == 0.f &&
                        appliedMut.getMeshes().front().boundsMax.x == 1.f &&
                        appliedMut.getMeshes().front().boundsMax.y == 1.f &&
                        appliedMut.getMeshes().front().renderAtoms.size() == 1 &&
                        appliedMut.getMeshes().front().renderAtoms[0].baseVertex == 0 &&
                        appliedMut.getMeshes().front().renderAtoms[0].triangleCount == 1 &&
                        appliedMut.getMeshes().front().renderAtoms[0].baseIndex == 0 &&
                        appliedMut.getMeshes().front().renderAtoms[0].geometrySliceLength == 3 &&
                        appliedMut.getMeshes().front().renderAtoms[0].materialId == 0,
                    "Built C# scene applied with incorrect unit/node/mesh state");
            require(appliedMut.orientationObject() ==
                        scene.getObject(core::Idstring("orientation_node")) &&
                        appliedMut.orientationObject() != &appliedMut,
                    "Built C# scene orientation node was not applied");
            require(applied.skeletonBones().size() == 2 &&
                        applied.skeletonBones()[0].nameHash == hashText("bone_hips") &&
                        applied.skeletonBones()[0].parentIndex == -1 &&
                        applied.skeletonBones()[0].localTransform[13] == 0.25f &&
                        applied.skeletonBones()[1].nameHash == hashText("bone_spine") &&
                        applied.skeletonBones()[1].parentIndex == 0 &&
                        applied.skeletonBones()[1].localTransform[13] == 0.5f,
                    "Built C# scene skeleton bones were not applied");
            require(applied.graphicGroups().size() == 2 &&
                        applied.graphicGroups().at(hashText("alternate_body")).size() == 2 &&
                        applied.graphicGroups().at(hashText("alternate_body"))[0] ==
                            hashText("mesh_node") &&
                        applied.graphicGroups().at(hashText("alternate_body"))[1] ==
                            hashText("bone_hips") &&
                        applied.graphicGroups().at(hashText("visible_parts")).size() == 1 &&
                        applied.graphicGroups().at(hashText("visible_parts"))[0] ==
                            hashText("bone_spine") &&
                        !applied.isGraphicGroupActive(hashText("alternate_body")) &&
                        applied.isGraphicGroupActive(hashText("visible_parts")) &&
                        !applied.isNodeGroupVisible(hashText("mesh_node")) &&
                        !applied.isNodeGroupVisible(hashText("bone_hips")) &&
                        applied.isNodeGroupVisible(hashText("bone_spine")),
                    "Built C# scene graphic groups were not applied");
            require(applied.hasAnimGroup(hashText("door_swing")) &&
                        applied.animGroupOrder().size() == 1 &&
                        applied.animGroupOrder()[0] == hashText("door_swing") &&
                        applied.animGroupLength(hashText("door_swing")) == 1.5f,
                    "Built C# scene animation groups were not applied");
            {
                SceneNode* animatedNode =
                    appliedMut.getObject(core::Idstring("mesh_node"));
                require(animatedNode != nullptr &&
                            appliedMut.setAnimGroupTime(hashText("door_swing"), 1.f),
                        "Built C# scene object animation could not be sampled");
                require(animatedNode->getLocalPosition().x == 0.f &&
                            animatedNode->getLocalPosition().y == 1.5f &&
                            animatedNode->getLocalPosition().z == 0.f &&
                            animatedNode->getLocalRotation().z == 0.7071068f &&
                            animatedNode->getLocalRotation().w == 0.7071068f,
                        "Built C# scene object animation track keys were not applied");
                require(appliedMut.stopAnimGroup(hashText("door_swing")) &&
                            animatedNode->getLocalPosition().y == 0.5f &&
                            animatedNode->getLocalRotation().w == 1.f,
                        "Built C# scene object animation reset did not restore rest keys");
            }
            {
                const auto& mi = appliedMut.getMeshes().front();
                require(mi.inverseBindPoses.size() == 2 &&
                            mi.inverseBindPoses[1].m[12] == 3.f &&
                            mi.inverseBindPoses[1].m[13] == 4.f &&
                            mi.inverseBindPoses[1].m[14] == 5.f &&
                            mi.globalSkinTransform.m[13] == 0.5f &&
                            mi.skinBlend == 0.75f &&
                            mi.rootBoneNode == scene.getObject(core::Idstring("bone_hips")) &&
                            mi.boneNodes.size() == 2 &&
                            mi.boneNodes[0] == scene.getObject(core::Idstring("bone_hips")) &&
                            mi.boneNodes[1] == scene.getObject(core::Idstring("bone_spine")) &&
                            mi.boneMappings.size() == 2 &&
                            mi.boneMappings[0].size() == 2 &&
                            mi.boneMappings[0][0] == 1 && mi.boneMappings[0][1] == 0 &&
                            mi.boneMappings[1][0] == 0 && mi.boneMappings[1][1] == 1,
                        "Built C# scene mesh skinning was not applied");
            }
            const auto* hinge = appliedMut.findConstraint(hashText("door_hinge"));
            const auto* anchor = appliedMut.findConstraint(hashText("static_anchor"));
            require(hinge != nullptr && hinge->enabled && anchor != nullptr && !anchor->enabled,
                    "Built C# scene constraints were not applied");
            require(probe.constraints.size() == 2 &&
                        probe.constraints[0].name.s() == "door_hinge" &&
                        probe.constraints[0].type == "limited_hinge" &&
                        probe.constraints[0].bodyA == "body" &&
                        probe.constraints[0].bodyB == "body_b_ref" &&
                        probe.constraints[0].pivotNode.s() == "root" &&
                        probe.constraints[0].twistAxisNode.s() == "mesh_node" &&
                        probe.constraints[0].twistAxisKind == 2 &&
                        probe.constraints[0].planeAxisNode.s() == "root" &&
                        probe.constraints[0].planeAxisKind == 1 &&
                        probe.constraints[0].twistMin == -45.f &&
                        probe.constraints[0].twistMax == 60.f &&
                        probe.constraints[0].coneY == 10.f &&
                        probe.constraints[0].coneZ == 20.f &&
                        probe.constraints[0].minAngle == -30.f &&
                        probe.constraints[0].maxAngle == 45.f &&
                        probe.constraints[0].minRestitution == 0.1f &&
                        probe.constraints[0].maxRestitution == 0.9f &&
                        probe.constraints[0].damping == 2.5f &&
                        probe.constraints[0].springConstant == 15.5f &&
                        probe.constraints[0].twistFreedom == 0.25f &&
                        probe.constraints[0].coneFreedom == 0.5f &&
                        probe.constraints[0].projection == 0.125f &&
                        probe.constraints[0].enabled &&
                        !probe.constraints[1].enabled &&
                        probe.constraints[1].type == "fixed",
                    "Built C# scene constraint metadata did not reach the apply hooks");
            // One physics body / applyCollider call per declared shape.
            require(probe.colliders.size() == 3 &&
                        probe.colliders[0].name.s() == "body" &&
                        !probe.colliders[0].collidesWithMover &&
                        probe.colliders[0].friction == 0.8f &&
                        probe.colliders[0].restitution == 0.2f &&
                        probe.colliders[0].linearDamping == 0.15f &&
                        probe.colliders[0].angularDamping == 0.35f &&
                        probe.colliders[0].givesStandingVelocity &&
                        probe.colliders[0].takesMoverForce &&
                        probe.colliders[0].sweep && probe.colliders[0].twoSided &&
                        !probe.colliders[0].collidesWithWheels &&
                        probe.colliders[0].getStandingWeight &&
                        probe.colliders[0].minorBody && probe.colliders[0].findable &&
                        probe.colliders[0].editable && probe.colliders[0].collidesWithCloth &&
                        probe.colliders[0].hardware && !probe.colliders[0].synchronized &&
                        probe.colliders[0].collisionScriptFilter == 7 &&
                        probe.colliders[0].collisionScriptQuietTime == 0.125f &&
                        probe.colliders[0].windCoefficient == 1.25f &&
                        probe.colliders[0].waterDensity == 0.5f &&
                        probe.colliders[0].shapes.size() == 3 &&
                        probe.colliders[0].shapes[1].shape ==
                            core::SceneAssetColliderShape::TriangleMesh &&
                        probe.colliders[0].shapes[1].geometry.positions.size() == 3 &&
                        probe.colliders[0].shapes[1].geometry.binormals.size() == 3 &&
                        probe.colliders[0].shapes[1].geometry.hasBones &&
                        probe.colliders[0].shapes[1].topology.faces.size() == 1 &&
                        probe.colliders[0].shapes[2].shape ==
                            core::SceneAssetColliderShape::ConvexHull &&
                        probe.colliders[0].shapes[2].geometry.positions.size() == 4 &&
                        probe.colliders[0].shapes[2].topology.faces.size() == 2,
                    "Built C# scene collider simulation metadata did not reach the apply hooks");
        }

        // Built unit descriptor round-trip (advanced fields).
        {
            auto builtUnit = source->readResource(hashText("built/unit"), hashText("scene"));
            require(builtUnit && builtUnit->type == csharp::ResourceType::Scene &&
                        builtUnit->scene.has_value() &&
                        builtUnit->scene->kind == core::SceneAssetKind::Unit &&
                        builtUnit->scene->entities.size() == 1,
                    "Built unit resource did not resolve to a canonical SceneAsset");
            const auto& unitEntity = builtUnit->scene->entities[0];
            require(unitEntity.animationStateMachine == "anims/unit_state_machine" &&
                        unitEntity.animationDef == "anims/unit_animation_def" &&
                        unitEntity.orientationNode == "orientation_node" &&
                        unitEntity.sequenceManagerResource == "sequences/unit.seq" &&
                        unitEntity.materialConfigResource == "materials/unit.cfg" &&
                        unitEntity.nodes.size() == 4 &&
                        unitEntity.nodes[1].name.s() == "orientation_node" &&
                        unitEntity.nodes[2].name.s() == "unit_bone" &&
                        unitEntity.nodes[3].name.s() == "unit_bone_tip" &&
                        unitEntity.nodes[3].parentIndex == 2,
                    "Built unit entity metadata/nodes did not round-trip");
            require(unitEntity.skeletonBones.size() == 2 &&
                        unitEntity.skeletonBones[0].name.s() == "unit_bone" &&
                        unitEntity.skeletonBones[0].parentIndex == -1 &&
                        unitEntity.skeletonBones[0].localTransform[13] == 1.f &&
                        unitEntity.skeletonBones[1].name.s() == "unit_bone_tip" &&
                        unitEntity.skeletonBones[1].parentIndex == 0 &&
                        unitEntity.skeletonBones[1].localTransform[13] == 2.f &&
                        unitEntity.graphicGroups.size() == 2 &&
                        unitEntity.graphicGroups[0].name.s() == "unit_visible" &&
                        unitEntity.graphicGroups[0].enabled &&
                        unitEntity.graphicGroups[1].name.s() == "unit_hidden" &&
                        !unitEntity.graphicGroups[1].enabled &&
                        unitEntity.animationGroups.size() == 1 &&
                        unitEntity.animationGroups[0].name.s() == "unit_spin" &&
                        unitEntity.objectAnimations.size() == 1 &&
                        unitEntity.objectAnimations[0].node.s() == "unit_root" &&
                        unitEntity.objectAnimations[0].position.interpolation ==
                            animation::Interpolation::Step &&
                        unitEntity.objectAnimations[0].position.positionKeys.size() == 2 &&
                        unitEntity.objectAnimations[0].position.positionKeys[1].z == 3.f &&
                        unitEntity.objectAnimations[0].rotation.enabled == false &&
                        unitEntity.objectAnimations[0].rotation.loop &&
                        unitEntity.constraints.size() == 1 &&
                        unitEntity.constraints[0].name.s() == "unit_hinge" &&
                        unitEntity.constraints[0].type == "ball_and_socket" &&
                        unitEntity.constraints[0].coneY == 30.f &&
                        unitEntity.constraints[0].coneZ == 15.f &&
                        unitEntity.constraints[0].enabled,
                    "Built unit advanced entity fields did not round-trip");
            const auto& unitMesh = unitEntity.meshes[0];
            require(unitMesh.skin.active && unitMesh.skin.rootBoneNode.s() == "unit_bone" &&
                        unitMesh.skin.boneNodes.size() == 2 &&
                        unitMesh.skin.boneNodes[1].s() == "unit_bone_tip" &&
                        unitMesh.skin.inverseBindPoses.size() == 2 &&
                        unitMesh.skin.inverseBindPoses[1][13] == 1.f &&
                        unitMesh.skin.globalSkinTransform[13] == 0.25f &&
                        unitMesh.skin.boneMappings.size() == 2 &&
                        unitMesh.skin.boneMappings[0].size() == 2 &&
                        unitMesh.skin.boneMappings[1][1] == 1 &&
                        unitMesh.skin.skinBlend == 0.5f,
                    "Built unit mesh skinning did not round-trip");
        }

        // Normal spawn paths (Scene::spawnUnit/spawnAsset) apply built C# unit descriptors
        // through the neutral loader registry, including assetExists-gated dispatch.
        {
            core::Scene scene;
            std::string capturedSequence;
            std::string capturedMaterial;
            std::string capturedResourceType;
            std::string capturedResourceName;
            scene.setAssetMetadataHooks(
                [&](const core::Idstring&, const std::string& sequence,
                    const std::string& material) {
                    capturedSequence = sequence;
                    capturedMaterial = material;
                },
                [&](const core::Idstring& type, const core::Idstring& name) {
                    capturedResourceType = type.s();
                    capturedResourceName = name.s();
                });
            const core::math::Quaternion rotation(0.f, 0.f, 0.7071068f, 0.7071068f);
            PhysicsMetadataProbe probe;
            {
                PhysicsMetadataProbeGuard probeGuard(probe);
                auto* spawned = scene.spawnUnit(core::Idstring("built/unit"), {1.f, 2.f, 3.f},
                                                rotation);
                require(spawned != nullptr && spawned->getName().s() == "built_unit" &&
                            spawned->getPosition().x == 1.f && spawned->getPosition().y == 2.f &&
                            spawned->getPosition().z == 3.f &&
                            spawned->getRotation().z == rotation.z &&
                            spawned->children().size() == 1 &&
                            spawned->children().front()->getName().s() == "unit_root" &&
                            spawned->getMeshes().size() == 1 &&
                            spawned->getMeshes().front().mesh.indexCount() == 6 &&
                            spawned->getMeshes().front().mesh.isSkinned() &&
                            spawned->getMeshes().front().boundsMin.x == -1.f &&
                            spawned->getMeshes().front().boundsMax.x == 1.f &&
                            spawned->getMeshes().front().renderAtoms.size() == 1 &&
                            spawned->getMeshes().front().renderAtoms[0].baseVertex == 0 &&
                            spawned->getMeshes().front().renderAtoms[0].baseIndex == 0 &&
                            spawned->getMeshes().front().renderAtoms[0].triangleCount == 1 &&
                            spawned->getMeshes().front().renderAtoms[0].geometrySliceLength == 3 &&
                            spawned->getMeshes().front().renderAtoms[0].materialId == 0 &&
                            spawned->getMeshes().front().atomMaterials.size() == 1 &&
                            spawned->getMeshes().front().atomMaterials[0].templateHash ==
                                0x1122334455667788ull &&
                            spawned->getMeshes().front().atomMaterials[0].intensity == 2.5f &&
                            spawned->getMeshes().front().atomMaterials[0].alphaRef == 0.75f &&
                            !spawned->getMeshes().front().atomMaterials[0].colorPass &&
                            spawned->getMeshes().front().atomMaterials[0].textures.size() == 1 &&
                            spawned->getMeshes().front().atomMaterials[0].textures[0].second ==
                                "textures/checker",
                        "Scene::spawnUnit did not apply the built C# unit model/material");
                require(capturedSequence == "sequences/unit.seq" &&
                            capturedMaterial == "materials/unit.cfg" &&
                            capturedResourceType == "unit" &&
                            capturedResourceName == "built_unit",
                        "Built unit resource metadata hooks did not receive advanced strings");
                require(spawned->orientationObject() ==
                            spawned->getObject(core::Idstring("orientation_node")) &&
                            spawned->orientationObject() != spawned,
                        "Built unit orientation node was not applied");
                require(spawned->skeletonBones().size() == 2 &&
                            spawned->skeletonBones()[0].nameHash == hashText("unit_bone") &&
                            spawned->skeletonBones()[0].parentIndex == -1 &&
                            spawned->skeletonBones()[0].localTransform[13] == 1.f &&
                            spawned->skeletonBones()[1].nameHash ==
                                hashText("unit_bone_tip") &&
                            spawned->skeletonBones()[1].parentIndex == 0 &&
                            spawned->skeletonBones()[1].localTransform[13] == 2.f,
                        "Built unit skeleton bones were not applied");
                require(spawned->graphicGroups().size() == 2 &&
                            spawned->graphicGroups().at(hashText("unit_visible"))[0] ==
                                hashText("unit_root") &&
                            spawned->graphicGroups().at(hashText("unit_hidden"))[0] ==
                                hashText("unit_bone") &&
                            spawned->isGraphicGroupActive(hashText("unit_visible")) &&
                            !spawned->isGraphicGroupActive(hashText("unit_hidden")) &&
                            spawned->isNodeGroupVisible(hashText("unit_root")) &&
                            !spawned->isNodeGroupVisible(hashText("unit_bone")),
                        "Built unit graphic groups were not applied");
                require(spawned->hasAnimGroup(hashText("unit_spin")) &&
                            spawned->animGroupOrder().size() == 1 &&
                            spawned->animGroupOrder()[0] == hashText("unit_spin") &&
                            spawned->animGroupLength(hashText("unit_spin")) == 2.f,
                        "Built unit animation groups were not applied");
                {
                    SceneNode* unitRoot = spawned->getObject(core::Idstring("unit_root"));
                    require(unitRoot != nullptr &&
                                spawned->setAnimGroupTime(hashText("unit_spin"), 2.f),
                            "Built unit object animation could not be sampled");
                    require(unitRoot->getLocalPosition().x == 1.f &&
                                unitRoot->getLocalPosition().y == 2.f &&
                                unitRoot->getLocalPosition().z == 3.f &&
                                unitRoot->getLocalRotation().w == 1.f &&
                                unitRoot->getLocalRotation().z == 0.f,
                            "Built unit object animation did not apply enabled position "
                            "track or skip disabled rotation track");
                    require(spawned->stopAnimGroup(hashText("unit_spin")) &&
                                unitRoot->getLocalPosition().x == 0.f &&
                                unitRoot->getLocalPosition().y == 0.f &&
                                unitRoot->getLocalPosition().z == 0.f,
                            "Built unit object animation reset did not restore rest keys");
                }
                {
                    const auto& mi = spawned->getMeshes().front();
                    require(mi.inverseBindPoses.size() == 2 &&
                                mi.inverseBindPoses[1].m[13] == 1.f &&
                                mi.globalSkinTransform.m[13] == 0.25f &&
                                mi.skinBlend == 0.5f &&
                                mi.rootBoneNode ==
                                    spawned->getObject(core::Idstring("unit_bone")) &&
                                mi.boneNodes.size() == 2 &&
                                mi.boneNodes[0] ==
                                    spawned->getObject(core::Idstring("unit_bone")) &&
                                mi.boneNodes[1] ==
                                    spawned->getObject(core::Idstring("unit_bone_tip")) &&
                                mi.boneMappings.size() == 2 &&
                                mi.boneMappings[0].size() == 2 &&
                                mi.boneMappings[0][0] == 1 &&
                                mi.boneMappings[0][1] == 0 &&
                                mi.boneMappings[1][0] == 0 &&
                                mi.boneMappings[1][1] == 1,
                            "Built unit mesh skinning was not applied");
                }
                const auto* constraint = spawned->findConstraint(hashText("unit_hinge"));
                require(constraint != nullptr && constraint->enabled &&
                            probe.constraints.size() == 1 &&
                            probe.constraints[0].name.s() == "unit_hinge" &&
                            probe.constraints[0].type == "ball_and_socket" &&
                            probe.constraints[0].bodyA == "body" &&
                            probe.constraints[0].bodyB == "body_b_ref" &&
                            probe.constraints[0].pivotNode.s() == "unit_root" &&
                            probe.constraints[0].twistAxisNode.s() == "unit_root" &&
                            probe.constraints[0].twistAxisKind == 1 &&
                            probe.constraints[0].planeAxisNode.s() == "unit_root" &&
                            probe.constraints[0].planeAxisKind == 0 &&
                            probe.constraints[0].coneY == 30.f &&
                            probe.constraints[0].coneZ == 15.f &&
                            probe.constraints[0].enabled && probe.colliders.empty(),
                        "Built unit constraint metadata did not reach the apply hooks");
            }
            core::Scene assetScene;
            auto* asset = assetScene.spawnAsset(core::Idstring("built/unit"), {4.f, 5.f, 6.f},
                                                core::math::Quaternion());
            require(asset != nullptr && asset->getName().s() == "built_unit" &&
                        asset->getPosition().x == 4.f && asset->getPosition().y == 5.f &&
                        asset->getPosition().z == 6.f && asset->children().size() == 1 &&
                        asset->getMeshes().size() == 1 &&
                        asset->getMeshes().front().atomMaterials.size() == 1,
                    "Scene::spawnAsset did not dispatch the built C# unit model/material");

            // Scene::spawnAsset can spawn a standalone built C# model resource directly.
            core::Scene modelScene;
            auto* modelObject = modelScene.spawnAsset(core::Idstring("built/model"),
                                                      {10.f, 11.f, 12.f}, rotation);
            require(modelObject != nullptr && modelObject->getPosition().x == 10.f &&
                        modelObject->getPosition().y == 11.f &&
                        modelObject->getPosition().z == 12.f &&
                        modelObject->getRotation().z == rotation.z &&
                        modelObject->getMeshes().size() == 1 &&
                        modelObject->getMeshes().front().mesh.indexCount() == 6 &&
                        modelObject->getMeshes().front().mesh.isSkinned() &&
                        modelObject->getMeshes().front().boundsMin.y == -1.f &&
                        modelObject->getMeshes().front().boundsMax.y == 1.f &&
                        modelObject->getMeshes().front().renderAtoms.size() == 2 &&
                        modelObject->getMeshes().front().renderAtoms[0].baseIndex == 0 &&
                        modelObject->getMeshes().front().renderAtoms[0].triangleCount == 1 &&
                        modelObject->getMeshes().front().renderAtoms[0].geometrySliceLength == 4 &&
                        modelObject->getMeshes().front().renderAtoms[1].baseIndex == 3 &&
                        modelObject->getMeshes().front().renderAtoms[1].materialId == 1 &&
                        modelObject->getMeshes().front().atomMaterials.size() == 2 &&
                        modelObject->getMeshes().front().atomMaterials[0].templateHash ==
                            0x1122334455667788ull &&
                        modelObject->getMeshes().front().atomMaterials[0].materialNameHash ==
                            hashText("paint") &&
                        modelObject->getMeshes().front().atomMaterials[0].intensity == 2.5f &&
                        !modelObject->getMeshes().front().atomMaterials[0].colorPass &&
                        modelObject->getMeshes().front().atomMaterials[1].materialNameHash ==
                            hashText("glass") &&
                        modelObject->getMeshes().front().atomMaterials[1].templateHash ==
                            0x2233445566778899ull &&
                        modelObject->getMeshes().front().atomMaterials[1].intensity == 3.5f &&
                        modelObject->getMeshes().front().atomMaterials[1].colorPass &&
                        modelObject->getMeshes().front().atomMaterials[1].textures.size() == 2 &&
                        modelObject->getMeshes().front().atomMaterials[1].textures[0].second ==
                            "textures/glass" &&
                        modelObject->getMeshes().front().atomMaterials[1].textures[1].second ==
                            "built/texture" &&
                        std::ranges::any_of(modelObject->getMeshes().front().atomMaterials,
                                            [](const MeshInstance::AtomMaterial& atom) {
                                                return atom.colorPass && atom.templateHash != 0;
                                            }),
                    "Scene::spawnAsset did not spawn the visible built C# model resource");
            auto* modelObject2 = modelScene.spawnAsset(core::Idstring("built/model"),
                                                       {20.f, 21.f, 22.f}, rotation);
            require(modelObject2 != nullptr && modelObject2->getPosition().x == 20.f &&
                        modelObject2->getPosition().y == 21.f &&
                        modelObject2->getPosition().z == 22.f,
                    "Scene::spawnAsset ignored the requested built model position");

            // Missing resource material slots must keep their index so later atoms keep
            // their aligned materials.
            {
                core::SceneAsset asset;
                asset.kind = core::SceneAssetKind::Unit;
                core::SceneAssetEntity entity;
                entity.id = core::Idstring("missing_material_unit");
                entity.hasGraphics = true;
                core::SceneAssetMesh mesh;
                mesh.geometry.positions = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}};
                mesh.topology.faces = {{0, 1, 2}};
                mesh.renderAtoms = {{0, 1, 0, 3, 0}, {0, 1, 0, 3, 1}};
                mesh.materialResources = {"missing/material", "built/material"};
                entity.meshes.push_back(std::move(mesh));
                asset.entities.push_back(std::move(entity));
                core::Scene alignedScene;
                auto* aligned = alignedScene.applySceneAssetEntity(asset.entities.front(), asset, false);
                require(aligned != nullptr && aligned->getMeshes().size() == 1 &&
                            aligned->getMeshes().front().atomMaterials.size() == 2 &&
                            aligned->getMeshes().front().atomMaterials[0].templateHash == 0 &&
                            aligned->getMeshes().front().atomMaterials[1].templateHash ==
                                0x1122334455667788ull &&
                            aligned->getMeshes().front().atomMaterials[1].materialNameHash ==
                                hashText("paint"),
                        "Missing material shifted later render atom materials");
            }
        }

        // Neutral model-asset seam consumed by ordinary loaders: no direct bridge call or
        // readResource() is required to obtain a built model.
        {
            auto normalModel = render::model::resolveModelAsset("built/model", "model");
            require(normalModel && normalModel->objects.at(0).hashName == hashText("cube#1") &&
                        normalModel->geometries.at(0).positions[0].x == -1.f &&
                        normalModel->geometries.at(0).vertexCount == 4 &&
                        normalModel->geometries.at(0).binormals.size() == 4 &&
                        normalModel->geometries.at(0).binormals[2].y == -1.f &&
                        normalModel->geometries.at(0).tangents.size() == 4 &&
                        normalModel->geometries.at(0).tangents[3].y == 1.f &&
                        normalModel->geometries.at(0).blendIndices.size() == 4 &&
                        normalModel->geometries.at(0).blendIndices[2][1] == 2 &&
                        normalModel->geometries.at(0).blendWeights.size() == 4 &&
                        normalModel->geometries.at(0).blendWeights[0][1] == 0.75f &&
                        normalModel->geometries.at(0).hasBones &&
                        normalModel->topologies.at(0).faces.size() == 2 &&
                        normalModel->materials.at(1).hashName == hashText("paint"),
                    "Neutral model-asset provider did not resolve the built C# model");
            normalModel->objects.at(0).hashName = hashText("mutated-by-loader");
            auto normalModelAgain = render::model::resolveModelAsset("built/model");
            require(normalModelAgain &&
                        normalModelAgain->objects.at(0).hashName == hashText("cube#1"),
                    "Neutral model-asset provider shared mutable cache storage");
            require(!render::model::resolveModelAsset("built/model_missing") &&
                        !render::model::resolveModelAsset("built/model_error") &&
                        !render::model::resolveModelAsset("built/model_mismatch") &&
                        !render::model::resolveModelAsset("lazy/fixture") &&
                        !render::model::resolveModelAsset("missing/model"),
                    "Neutral model-asset provider resolved invalid/missing/raw entries");

            // A small format loader consumes the neutral seam when resolving a resource-path
            // model referenced by a scene descriptor.
            int resolvedVertices = 0;
            core::SceneAssetLoader modelPathLoader;
            modelPathLoader.id = "csharp-mount-model-path-fixture";
            modelPathLoader.priority = 200;
            modelPathLoader.loadSceneAsset =
                [&](const core::Scene&, const std::string& path, bool)
                -> std::optional<core::SceneAsset> {
                if (path != "normal/model_scene") return std::nullopt;
                auto model = render::model::resolveModelAsset("built/model", "model");
                if (!model) return std::nullopt;
                const auto geometry = model->geometries.find(0);
                if (geometry == model->geometries.end()) return std::nullopt;
                resolvedVertices = static_cast<int>(geometry->second.vertexCount);
                core::SceneAsset asset;
                asset.kind = core::SceneAssetKind::Unit;
                asset.sourcePath = path;
                core::SceneAssetEntity entity;
                entity.id = core::Idstring("model_unit");
                entity.hasGraphics = true;
                core::SceneAssetNode node;
                node.name = core::Idstring("model_node");
                node.parentIndex = -1;
                entity.nodes.push_back(node);
                asset.entities.push_back(std::move(entity));
                return asset;
            };
            core::SceneAssetLoaderRegistry::instance().registerLoader(std::move(modelPathLoader));
            struct ModelPathRemover {
                ~ModelPathRemover() {
                    core::SceneAssetLoaderRegistry::instance()
                        .unregisterLoader("csharp-mount-model-path-fixture");
                }
            } modelPathRemover;
            (void)modelPathRemover;
            core::Scene scene;
            scene.load("normal/model_scene", false);
            const auto& units = scene.getUnits();
            require(resolvedVertices == 4 && units.size() == 1 &&
                        units.front()->getName().s() == "model_unit" &&
                        units.front()->children().size() == 1 &&
                        units.front()->children().front()->getName().s() == "model_node",
                    "Normal scene load did not resolve the built model through the neutral seam");
        }

        // A higher-priority bridge loader must delegate non-C# paths to existing loaders.
        {
            core::SceneAssetLoader fallbackLoader;
            fallbackLoader.id = "csharp-mount-fallback-fixture";
            fallbackLoader.priority = 50;
            fallbackLoader.loadSceneAsset = [](const core::Scene&, const std::string& path, bool)
                -> std::optional<core::SceneAsset> {
                if (path != "fallback/scene") return std::nullopt;
                core::SceneAsset asset;
                asset.kind = core::SceneAssetKind::Unit;
                asset.sourcePath = path;
                core::SceneAssetEntity entity;
                entity.id = core::Idstring("fallback_unit");
                entity.position = {4.f, 5.f, 6.f};
                asset.entities.push_back(entity);
                return asset;
            };
            core::SceneAssetLoaderRegistry::instance().registerLoader(std::move(fallbackLoader));
            struct FallbackRemover {
                ~FallbackRemover() {
                    core::SceneAssetLoaderRegistry::instance()
                        .unregisterLoader("csharp-mount-fallback-fixture");
                }
            } fallbackRemover;
            (void)fallbackRemover;
            core::Scene scene;
            scene.load("fallback/scene", false);
            const auto& units = scene.getUnits();
            require(units.size() == 1 && units.front()->getName().s() == "fallback_unit" &&
                        units.front()->getPosition().x == 4.f &&
                        units.front()->getPosition().y == 5.f &&
                        units.front()->getPosition().z == 6.f,
                    "C# bridge loader did not delegate to the next scene-asset loader");
        }

        // Missing, invalid type and throwing C# loaders fail cleanly through the bridge.
        require(source->exists(hashText("built/missing"), hashText("missing")) &&
                    !source->readResource(hashText("built/missing"), hashText("missing")),
                "Missing built resource did not return empty");
        require(source->exists(hashText("built/error"), hashText("error")) &&
                    !source->readResource(hashText("built/error"), hashText("error")),
                "Throwing builder loader did not return empty");
        require(source->exists(hashText("built/mismatch"), hashText("mismatch")) &&
                    !source->readResource(hashText("built/mismatch"), hashText("mismatch")),
                "Type-mismatched built resource was accepted");
        require(bridge.activeSourceCount() == 1 &&
                    !bridge.resolveModel("built/model_missing") &&
                    !bridge.resolve("built/model_missing", csharp::ResourceType::Model) &&
                    !bridge.resolveScene("missing/scene") &&
                    !bridge.resolveMaterial("built/material_missing") &&
                    !bridge.resolveTexture("built/texture_missing"),
                "Bridge resolved missing resources");
        require(!bridge.resolveModel("built/model_error") &&
                    !bridge.resolve("built/model_error", csharp::ResourceType::Model),
                "Bridge propagated a throwing C# resource loader");
        require(!bridge.resolveModel("built/model_mismatch") &&
                    !bridge.resolve("built/model_mismatch", csharp::ResourceType::Model) &&
                    !bridge.resolve("built/mismatch", "mismatch", csharp::ResourceType::Model) &&
                    !bridge.resolveModel("built/mismatch"),
                "Bridge accepted an invalid or type-mismatched built resource");

        const auto heldSynthetic = *synthetic;
        const auto heldLazy = *lazy;
        const auto heldBuiltModel = *builtModel;
        const auto heldBuiltTexture = *builtTexture;
        const auto heldBuiltMaterial = *builtMaterial;
        const auto heldBuiltScene = *builtScene;
        const auto heldBridgeModel = bridge.resolveModel("built/model");
        const auto heldBridgeTexture = bridge.resolveTexture("built/texture");
        const auto heldBridgeMaterial = bridge.resolveMaterial("built/material");
        const auto heldBridgeScene = bridge.resolveScene("built/scene");
        require(heldBridgeModel.has_value() && heldBridgeTexture.has_value() &&
                    heldBridgeMaterial.has_value() && heldBridgeScene.has_value(),
                "Bridge did not return owned copies before unmount");
        require(registry.disableMount("csharp-fixture"), "Could not disable the managed mount");
        output.expect({"[C#] mount unmounted"});
        require(!registry.sourceFor("csharp-fixture"), "Disabled managed mount still has a source");
        require(!registry.listMounts()[0].mounted && registry.isInstalled("csharp-fixture"),
                "Managed mount status after disable is incorrect");
        require(bridge.activeSourceCount() == 0 &&
                    core::SceneAssetLoaderRegistry::instance().findLoader(
                        csharp::CSharpResourceBridge::LoaderId) == nullptr,
                "C# resource bridge stayed active after unmount");
        require(!bridge.resolveModel("built/model") &&
                    !bridge.resolveTexture("built/texture") &&
                    !bridge.resolveMaterial("built/material") &&
                    !bridge.resolveScene("built/scene"),
                "C# resource bridge resolved resources after unmount");
        require(!render::model::resolveModelAsset("built/model", "model"),
                "Neutral model-asset provider resolved resources after unmount");
        require(!core::resolveMaterialAsset("built/material", "material"),
                "Neutral material-asset provider resolved resources after unmount");
        require(!render::resolveTextureAsset("built/texture", "texture") &&
                    render::textureAssetProviderGeneration() != initialProviderEpoch,
                "Neutral texture-asset provider failed to invalidate GPU cache epoch on unmount");
        {
            core::Scene scene;
            require(scene.spawnAsset(core::Idstring("built/unit"), {1.f, 2.f, 3.f},
                                     core::math::Quaternion()) == nullptr,
                    "Scene::spawnAsset still claimed a built unit after unmount");
        }

        // Outstanding bytes must remain valid after both mount-owned state and the source drop.
        require(heldSynthetic.size() == 3 && heldSynthetic[0] == 0x00 &&
                    heldSynthetic[1] == 0x42 && heldSynthetic[2] == 0xff,
                "Native asset bytes dangled after unmount");
        require(heldLazy.size() == 2 && heldLazy[0] == 0x4c && heldLazy[1] == 1,
                "Lazy asset bytes dangled after unmount");
        auto afterUnmount = source->read(hashText("synthetic/fixture"), hashText("bin"));
        require(afterUnmount && afterUnmount->size() == 3 && (*afterUnmount)[1] == 0x42,
                "Outstanding source snapshot stopped reading after unmount");
        auto lazyAfterUnmount = source->read(hashText("lazy/fixture"), hashText("model"));
        require(lazyAfterUnmount && lazyAfterUnmount->size() == 2 && (*lazyAfterUnmount)[1] == 1,
                "Outstanding lazy snapshot stopped reading after unmount");
        // Cached/held built resources must remain valid after unmount and source drop.
        auto cachedAfterUnmount = source->readResource(hashText("built/model"), hashText("model"));
        require(cachedAfterUnmount && cachedAfterUnmount->model &&
                    cachedAfterUnmount->model->objects.at(0).hashName == hashText("cube#1"),
                "Built resource snapshot stopped reading after unmount");
        require(heldBuiltModel.model &&
                    heldBuiltModel.model->objects.at(0).hashName == hashText("cube#1") &&
                    heldBuiltModel.model->geometries.at(0).positions[0].x == -1.f,
                "Held built model dangled after unmount");
        require(heldBuiltTexture.texture && heldBuiltTexture.texture->pixels.size() == 8 &&
                    heldBuiltTexture.texture->pixels[7] == 128,
                "Held built texture dangled after unmount");
        require(heldBuiltMaterial.material &&
                    heldBuiltMaterial.material->intensity == 2.5f &&
                    heldBuiltMaterial.material->name.s() == "paint",
                "Held built material dangled after unmount");
        require(heldBuiltScene.scene && heldBuiltScene.scene->entities.size() == 1 &&
                    heldBuiltScene.scene->entities[0].id.s() == "prop" &&
                    heldBuiltScene.scene->entities[0].position.x == 1.f &&
                    heldBuiltScene.scene->entities[0].meshes[0].atomMaterials.size() == 1,
                "Held built scene dangled after unmount");
        source.reset();
        require(heldSynthetic.size() == 3 && heldSynthetic[2] == 0xff,
                "Asset bytes depended on the source lifetime");
        require(heldBuiltModel.model &&
                    heldBuiltModel.model->geometries.at(0).positions[0].x == -1.f &&
                    heldBuiltTexture.texture && heldBuiltTexture.texture->pixels[0] == 10 &&
                    heldBuiltMaterial.material && heldBuiltMaterial.material->intensity == 2.5f &&
                    heldBuiltScene.scene && heldBuiltScene.scene->entities[0].position.z == 3.f,
                "Built resource copies depended on the source lifetime");
        require(heldBridgeModel && heldBridgeModel->objects.at(0).hashName == hashText("cube#1") &&
                    heldBridgeTexture && heldBridgeTexture->pixels[0] == 10 &&
                    heldBridgeMaterial && heldBridgeMaterial->intensity == 2.5f &&
                    heldBridgeScene && heldBridgeScene->entities[0].id.s() == "prop",
                "Bridge resource copies dangled after unmount/source drop");

        // Mounting again builds a fresh source; the previous snapshot stays intact.
        require(registry.enableMount("csharp-fixture", 7), "Could not re-enable the managed mount");
        output.expect({"[C#] mount mounted", "[C#] loaders 1/13/14"});
        require(bridge.activeSourceCount() == 1 &&
                    core::SceneAssetLoaderRegistry::instance().findLoader(
                        csharp::CSharpResourceBridge::LoaderId) != nullptr,
                "C# resource bridge did not re-register after remount");
        auto reopenedMountSource = registry.sourceFor("csharp-fixture");
        auto reopened = std::static_pointer_cast<csharp::CSharpPackageSource>(reopenedMountSource);
        require(reopened != nullptr && hasAsset(reopened, "synthetic/fixture", "bin"),
                "Re-enabled managed mount did not rebuild its source");
        auto reloadedLazy = reopened->read(hashText("lazy/fixture"), hashText("model"));
        require(reloadedLazy && reloadedLazy->size() == 2 && (*reloadedLazy)[1] == 2,
                "Re-mounted lazy resource did not invoke a fresh loader");
        require(heldLazy[1] == 1, "Old lazy snapshot changed after remount");
        auto reloadedBuilt = reopened->readResource(hashText("built/model"), hashText("model"));
        require(reloadedBuilt && reloadedBuilt->model &&
                    reloadedBuilt->model->objects.at(0).hashName == hashText("cube#2"),
                "Re-mounted built resource did not invoke a fresh loader");
        require(heldBuiltModel.model &&
                    heldBuiltModel.model->objects.at(0).hashName == hashText("cube#1"),
                "Old built snapshot changed after remount");
        auto reloadedBridgeModel = bridge.resolveModel("built/model");
        require(reloadedBridgeModel &&
                    reloadedBridgeModel->objects.at(0).hashName == hashText("cube#2"),
                "Bridge did not resolve the remounted built resource");
        auto reloadedNormalModel = render::model::resolveModelAsset("built/model", "model");
        require(reloadedNormalModel &&
                    reloadedNormalModel->objects.at(0).hashName == hashText("cube#2"),
                "Neutral model-asset provider did not resolve the remounted built model");
        auto reloadedProviderTexture = render::resolveTextureAsset("built/texture", "texture");
        require(reloadedProviderTexture && reloadedProviderTexture->pixels[0] == 77 &&
                    reloadedProviderTexture->generation != initialProviderEpoch,
                "Remounted C# texture did not expose a fresh payload/generation");
        auto reloadedBridgeScene = bridge.resolveScene("built/scene");
        require(reloadedBridgeScene && reloadedBridgeScene->entities.size() == 1,
                "Bridge did not resolve the remounted built scene");
        require(heldBridgeModel && heldBridgeModel->objects.at(0).hashName == hashText("cube#1") &&
                    heldBridgeScene && heldBridgeScene->entities[0].id.s() == "prop",
                "Bridge snapshot changed after remount");
        require(registry.disableMount("csharp-fixture"), "Could not disable the remounted fixture");
        output.expect({"[C#] mount unmounted"});
        require(bridge.activeSourceCount() == 0 &&
                    core::SceneAssetLoaderRegistry::instance().findLoader(
                        csharp::CSharpResourceBridge::LoaderId) == nullptr &&
                    !render::model::resolveModelAsset("built/model"),
                "C# resource bridge stayed active after final unmount");

        // Partial mount failure releases loaders registered before the throw; the next
        // successful mount must not accumulate loader delegates from the failed attempt.
        {
            const fs::path failDirectory = fixture.root / "failgame";
            fs::create_directories(failDirectory);
            std::ofstream marker(failDirectory / "fail_mount.marker", std::ios::binary);
            marker << "fail";
            marker.close();
            registry.setOverridePath("csharp-fixture", failDirectory);
            registry.discoverAll();
            output.expect({"[C#] mount initialized"});
            require(registry.isInstalled("csharp-fixture"),
                    "Partial-failure fixture directory was not recognized");
            bool mountFailed = false;
            try {
                (void)registry.enableMount("csharp-fixture", 7);
            } catch (const std::exception&) {
                mountFailed = true;
            }
            require(mountFailed, "The partial mount failure did not propagate");
            output.expect({"[C#] mount unmounted"});
            require(!registry.sourceFor("csharp-fixture") &&
                        !registry.listMounts()[0].mounted && bridge.activeSourceCount() == 0 &&
                        core::SceneAssetLoaderRegistry::instance().findLoader(
                            csharp::CSharpResourceBridge::LoaderId) == nullptr &&
                        !render::model::resolveModelAsset("partial/built"),
                    "Failed partial mount left state behind");
            registry.setOverridePath("csharp-fixture", fixture.game);
            registry.discoverAll();
            output.expect({"[C#] mount initialized"});
            require(registry.enableMount("csharp-fixture", 7),
                    "Could not re-enable after partial mount failure");
            output.expect({"[C#] mount mounted", "[C#] loaders 1/13/14"});
            require(render::model::resolveModelAsset("built/model", "model").has_value(),
                    "Neutral model provider did not recover after partial mount failure");
            require(registry.disableMount("csharp-fixture"),
                    "Could not disable the post-failure mount");
            output.expect({"[C#] mount unmounted"});
            registry.setOverridePath("csharp-fixture", fs::path{});
        }

        // Concurrent background reads from an already-obtained source must stay safe while
        // another thread mounts/unmounts and releases managed loader delegates.
        {
            std::mutex sourceMutex;
            std::shared_ptr<csharp::CSharpPackageSource> currentSource;
            std::atomic<bool> stop{false};
            std::atomic<bool> failed{false};
            std::thread reader([&] {
                while (!stop.load()) {
                    std::shared_ptr<csharp::CSharpPackageSource> held;
                    {
                        std::lock_guard lock(sourceMutex);
                        held = currentSource;
                    }
                    if (!held) continue;
                    try {
                        (void)held->read(hashText("lazy/fixture"), hashText("model"));
                        (void)held->read(hashText("synthetic/fixture"), hashText("bin"));
                        (void)held->readResource(hashText("built/model"), hashText("model"));
                    } catch (...) {
                        failed.store(true);
                        stop.store(true);
                    }
                }
            });
            for (int i = 0; i < 12; ++i) {
                require(registry.enableMount("csharp-fixture", 7),
                        "Could not enable mount during concurrent read stress");
                output.expect({"[C#] mount mounted", "[C#] loaders 1/13/14"});
                auto freshMountSource = registry.sourceFor("csharp-fixture");
                auto fresh = std::static_pointer_cast<csharp::CSharpPackageSource>(freshMountSource);
                require(fresh != nullptr, "Stress mount has no C# package source");
                {
                    std::lock_guard lock(sourceMutex);
                    currentSource = fresh;
                }
                std::this_thread::yield();
                require(registry.disableMount("csharp-fixture"),
                        "Could not disable mount during concurrent read stress");
                output.expect({"[C#] mount unmounted"});
                {
                    std::lock_guard lock(sourceMutex);
                    currentSource.reset();
                }
            }
            stop.store(true);
            reader.join();
            require(!failed.load(), "Concurrent C# resource read failed while unmounting");
        }

        // With discovery unavailable, initialize refreshes installed state to false.
        providers.unregisterProvider("csharp-mount-fixture");
        registry.discoverAll();
        output.expect({"[C#] mount initialized"});
        require(!registry.isInstalled("csharp-fixture") &&
                    !registry.enableMount("csharp-fixture", 7) &&
                    registry.listMounts()[0].installDir.empty(),
                "Managed mount stayed installed without a discovery provider");
        output.expect({});

        // Explicit mount override paths remain available through InitializeContext.
        registry.setOverridePath("csharp-fixture", fixture.game);
        registry.discoverAll();
        output.expect({"[C#] mount initialized"});
        require(registry.isInstalled("csharp-fixture") &&
                    registry.listMounts()[0].installDir == fixture.game,
                "Managed mount did not use the configured override directory");

        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
