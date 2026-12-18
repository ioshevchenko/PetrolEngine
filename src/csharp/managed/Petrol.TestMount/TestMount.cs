using Petrol;

public sealed class TestMount : BaseGameMount
{
    private const uint FixtureAppId = 4242;
    private const string FixtureAssetPath = "synthetic/fixture";
    private const string DiscoveredAssetPath = "discovered/from_directory";
    private const string LazyAssetPath = "lazy/fixture";
    private const string AssetExtension = "bin";
    private const string BuiltModelPath = "built/model";
    private const string BuiltExtModelPath = "built/ext_model";
    private const string BuiltTexturePath = "built/texture";
    private const string BuiltMaterialPath = "built/material";
    private const string BuiltVisibleMaterialPath = "built/visible_material";
    private const string BuiltScenePath = "built/scene";
    private const string BuiltUnitPath = "built/unit";
    private const string FailMountMarker = "fail_mount.marker";
    private const string BuiltMissingPath = "built/missing";
    private const string BuiltErrorPath = "built/error";
    private const string BuiltMismatchPath = "built/mismatch";
    private const string BuiltModelMissingPath = "built/model_missing";
    private const string BuiltModelErrorPath = "built/model_error";
    private const string BuiltModelMismatchPath = "built/model_mismatch";

    private static int s_lazyLoads;
    private static int s_builtModelLoads;
    private static int s_builtTextureLoads;
    private string? _directory;

    public override string Ident => "csharp-fixture";
    public override string Title => "C# Fixture Mount";
    public override uint SteamAppId => FixtureAppId;
    public override string? InstallDirectory => _directory;

    public override void Initialize(InitializeContext context)
    {
        _directory = context.GetOverrideDirectory(Ident) ?? context.GetAppDirectory(SteamAppId);
        if (_directory is null && context.IsAppInstalled(SteamAppId))
            _directory = context.GetAppDirectory(SteamAppId);
        Engine.Log("mount initialized");
    }

    public override void Mount(MountContext context)
    {
        if (_directory is null)
            throw new InvalidOperationException("The fixture mount was not initialized.");

        if (File.Exists(Path.Combine(_directory, FailMountMarker)))
        {
            context.RegisterResourceLoader(ResourceType.Model, "partial/raw", () => new byte[] { 1, 2, 3 });
            context.RegisterResourceLoader(ResourceType.Model, "partial/built", () =>
            {
                var builder = new ModelBuilder { Name = "partial" };
                builder.AddVertex(new Vec3(0f, 0f, 0f));
                builder.AddVertex(new Vec3(1f, 0f, 0f));
                builder.AddVertex(new Vec3(0f, 1f, 0f));
                builder.AddTriangle(0, 1, 2);
                return builder.Build();
            });
            throw new InvalidOperationException("fixture partial mount failure");
        }

        var discovered = Path.Combine(_directory, "discovery.bin");
        context.AddAsset(DiscoveredAssetPath, AssetExtension, File.ReadAllBytes(discovered));

        var synthetic = new byte[] { 0x00, 0x42, 0xff };
        context.AddAsset(FixtureAssetPath, AssetExtension, synthetic);
        // The host must own a copy; later managed mutations must not reach the asset.
        synthetic[0] = 0x7f;

        context.RegisterResourceLoader(ResourceType.Model, LazyAssetPath, () =>
        {
            var call = Interlocked.Increment(ref s_lazyLoads);
            return new byte[] { 0x4c, call <= 0xff ? (byte)call : (byte)0xff };
        });

        context.RegisterResourceLoader(ResourceType.Model, BuiltModelPath, () =>
        {
            var call = Interlocked.Increment(ref s_builtModelLoads);
            var builder = new ModelBuilder { Name = $"cube#{call}", HasBones = true };
            builder.AddVertex(new Vec3(-1f, -1f, 0f), new Vec3(0f, 0f, -1f), new Vec2(0f, 0f));
            builder.AddVertex(new Vec3(1f, -1f, 0f), new Vec3(0f, 0f, -1f), new Vec2(1f, 0f));
            builder.AddVertex(new Vec3(1f, 1f, 0f), new Vec3(0f, 0f, -1f), new Vec2(1f, 1f));
            builder.AddVertex(new Vec3(-1f, 1f, 0f), new Vec3(0f, 0f, -1f), new Vec2(0f, 1f));
            builder.Binormals.Add(new Vec3(0f, 1f, 0f));
            builder.Binormals.Add(new Vec3(0f, 1f, 0f));
            builder.Binormals.Add(new Vec3(0f, -1f, 0f));
            builder.Binormals.Add(new Vec3(0f, -1f, 0f));
            builder.Tangents.Add(new Vec3(1f, 0f, 0f));
            builder.Tangents.Add(new Vec3(1f, 0f, 0f));
            builder.Tangents.Add(new Vec3(1f, 0f, 0f));
            builder.Tangents.Add(new Vec3(0f, 1f, 0f));
            builder.BlendIndices.Add(new BlendIndex4(0, 1, 0, 0));
            builder.BlendIndices.Add(new BlendIndex4(1, 0, 0, 0));
            builder.BlendIndices.Add(new BlendIndex4(1, 2, 0, 0));
            builder.BlendIndices.Add(new BlendIndex4(0, 3, 0, 0));
            builder.BlendWeights.Add(new BlendWeight4(0.25f, 0.75f, 0f, 0f));
            builder.BlendWeights.Add(new BlendWeight4(1f, 0f, 0f, 0f));
            builder.BlendWeights.Add(new BlendWeight4(0.5f, 0.25f, 0.25f, 0f));
            builder.BlendWeights.Add(new BlendWeight4(0.6f, 0.4f, 0f, 0f));
            builder.AddTriangle(0, 1, 2);
            builder.AddTriangle(0, 2, 3);
            builder.AddMaterial("paint", 0, 1);
            builder.AddMaterial("glass", 1, 1);
            var resource = builder.Build();
            // The builder snapshot must already own its serialized bytes.
            builder.Positions[0] = new Vec3(99f, 99f, 99f);
            GC.Collect();
            GC.WaitForPendingFinalizers();
            return resource;
        });

        context.RegisterResourceLoader(ResourceType.Model, BuiltExtModelPath, () =>
        {
            var builder = new ModelBuilder { Name = "ext_model" };
            for (var i = 0; i < 3; i++)
                builder.AddVertex(new Vec3(i, i * 2f, 0f), new Vec3(0f, 0f, 1f), new Vec2(i * 0.25f, 0.5f));
            builder.Uv1.Add(new Vec2(0.1f, 0.2f));
            builder.Uv1.Add(new Vec2(0.3f, 0.4f));
            builder.Uv1.Add(new Vec2(0.5f, 0.6f));
            builder.Colors.Add(new Vec4(1f, 0.5f, 0.25f, 1f));
            builder.Colors.Add(new Vec4(0.2f, 0.4f, 0.6f, 0.8f));
            builder.Colors.Add(new Vec4(0f, 0f, 0f, 0.5f));
            builder.Tangents.Add(new Vec3(1f, 0f, 0f));
            builder.Tangents.Add(new Vec3(0f, 1f, 0f));
            builder.Tangents.Add(new Vec3(0f, 0f, 1f));
            builder.Binormals.Add(new Vec3(0f, 1f, 0f));
            builder.Binormals.Add(new Vec3(0f, 0f, 1f));
            builder.Binormals.Add(new Vec3(1f, 0f, 0f));
            builder.AddTriangle(0, 1, 2);
            return builder.Build();
        });

        context.RegisterResourceLoader(ResourceType.Texture, BuiltTexturePath, () =>
        {
            var call = Interlocked.Increment(ref s_builtTextureLoads);
            var pixels = new byte[] { call <= 1 ? (byte)10 : (byte)77, 20, 30, 255, 40, 50, 60, 128 };
            var builder = new TextureBuilder { Width = 2, Height = 1, Format = "rgba8" };
            builder.SetPixels(pixels);
            var resource = builder.Build();
            pixels[0] = 250;
            GC.Collect();
            GC.WaitForPendingFinalizers();
            return resource;
        });

        context.RegisterResourceLoader(ResourceType.Material, BuiltMaterialPath, () =>
        {
            var builder = new MaterialBuilder("paint")
                .SetTemplateHash(0x1122334455667788ul)
                .SetTexture("color", "textures/checker")
                .SetIntensity(2.5f)
                .SetAlphaRef(0.75f)
                .SetColorPass(false);
            var resource = builder.Build();
            builder.SetIntensity(99f);
            return resource;
        });

        context.RegisterResourceLoader(ResourceType.Material, BuiltVisibleMaterialPath, () =>
        {
            // Main-pass visible material for the "glass" slot of BuiltModelPath.
            var builder = new MaterialBuilder("glass")
                .SetTemplateHash(0x2233445566778899ul)
                .SetTexture("color", "textures/glass")
                .SetTexture("diffuse_texture", BuiltTexturePath)
                .SetIntensity(3.5f)
                .SetAlphaRef(0.4f)
                .SetColorPass(true);
            var resource = builder.Build();
            builder.SetIntensity(99f);
            return resource;
        });

        context.RegisterResourceLoader(ResourceType.Scene, BuiltScenePath, () =>
        {
            var material = new MaterialBuilder("paint")
                .SetTemplateHash(0x0102030405060708ul)
                .SetTexture("color", "textures/checker")
                .SetIntensity(1.5f)
                .SetAlphaRef(0.25f)
                .SetColorPass(true)
                .SetShader("source/lightmapped")
                .SetFlag("ALPHA_TEST")
                .AddFlag("NO_CULL")
                .SetParameter("alphaRef", 0.25f)
                .SetParameter("offset", new Vec2(1f, 2f))
                .SetParameter("tint", new Vec3(0.5f, 0.75f, 1f))
                .SetParameter("color", new Vec4(0.1f, 0.2f, 0.3f, 0.4f));
            var scene = new SceneBuilder
            {
                Kind = SceneAssetKind.Scene,
                SourcePath = "scenes/fixture",
            };
            scene.Materials.Add(material);
            var group = new SceneMaterialGroupBuilder { Name = "visible", Enabled = false };
            group.Nodes.Add("mesh_node");
            scene.MaterialGroups.Add(group);

            var entity = scene.AddEntity("prop");
            entity.SourcePath = "units/prop";
            entity.Position = new Vec3(1f, 2f, 3f);
            entity.Rotation = new Quat(0f, 0f, 0.7071068f, 0.7071068f);
            entity.Slot = 4;
            entity.HasGraphics = true;
            entity.AnimationStateMachine = "anims/prop_state_machine";
            entity.AnimationDef = "anims/prop_animation_def";
            entity.OrientationNode = "orientation_node";
            entity.SequenceManagerResource = "sequences/prop.seq";
            entity.MaterialConfigResource = "materials/prop.cfg";
            entity.Root.Position = new Vec3(0.5f, 0f, 0f);

            var rootNode = new SceneNodeBuilder { Name = "root", ParentIndex = -1 };
            rootNode.Local.Position = new Vec3(1f, 0f, 0f);
            entity.Nodes.Add(rootNode);
            var meshNode = new SceneNodeBuilder
            {
                Name = "mesh_node",
                ParentIndex = 0,
                ShadowCaster = true,
                LodGroup = 2,
                LodIndex = 1,
                MaxDistance = 25f,
            };
            meshNode.Local.Position = new Vec3(0f, 0.5f, 0f);
            meshNode.Local.Scale = new Vec3(2f, 2f, 2f);
            entity.Nodes.Add(meshNode);
            // Offset cancels root+mesh translation so the orientation node coincides with
            // the unit root at spawn and leaves the unit transform unchanged.
            var orientationNode = new SceneNodeBuilder { Name = "orientation_node", ParentIndex = 1 };
            orientationNode.Local.Position = new Vec3(-1f, -0.5f, 0f);
            entity.Nodes.Add(orientationNode);
            var hipNode = new SceneNodeBuilder { Name = "bone_hips", ParentIndex = 1 };
            hipNode.Local.Position = new Vec3(0f, 0.25f, 0f);
            entity.Nodes.Add(hipNode);
            var spineNode = new SceneNodeBuilder { Name = "bone_spine", ParentIndex = 3 };
            spineNode.Local.Position = new Vec3(0f, 0.5f, 0f);
            entity.Nodes.Add(spineNode);

            var hipsBone = new SceneBoneBuilder { Name = "bone_hips", ParentIndex = -1 };
            hipsBone.SetLocalTransform(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0.25f, 0f, 1f,
            });
            entity.SkeletonBones.Add(hipsBone);
            var spineBone = new SceneBoneBuilder { Name = "bone_spine", ParentIndex = 0 };
            spineBone.SetLocalTransform(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0.5f, 0f, 1f,
            });
            entity.SkeletonBones.Add(spineBone);

            var alternateGroup = new SceneGraphicGroupBuilder { Name = "alternate_body", Enabled = false };
            alternateGroup.Nodes.Add("mesh_node");
            alternateGroup.Nodes.Add("bone_hips");
            entity.GraphicGroups.Add(alternateGroup);
            var visibleGroup = new SceneGraphicGroupBuilder { Name = "visible_parts", Enabled = true };
            visibleGroup.Nodes.Add("bone_spine");
            entity.GraphicGroups.Add(visibleGroup);

            var swingGroup = new SceneAnimationGroupBuilder { Name = "door_swing" };
            swingGroup.Nodes.Add("mesh_node");
            entity.AnimationGroups.Add(swingGroup);

            var positionTrack = new AnimationTrackBuilder
            {
                BoneNameHash = 0x1122334455667788ul,
                TargetName = "mesh_node.position",
                Interpolation = AnimationInterpolation.Linear,
                StartTime = 0f,
                Duration = 1.25f,
                Loop = true,
                Enabled = true,
            };
            positionTrack.AddPositionKey(0f, new Vec3(0f, 0.5f, 0f));
            positionTrack.AddPositionKey(1f, new Vec3(0f, 1.5f, 0f));
            positionTrack.AddScaleKey(0.25f, new Vec3(1f, 1f, 1f));
            positionTrack.AddScaleKey(0.75f, new Vec3(2f, 2f, 2f));
            var rotationTrack = new AnimationTrackBuilder
            {
                BoneNameHash = 0x8877665544332211ul,
                TargetName = "mesh_node.rotation",
                Interpolation = AnimationInterpolation.CubicHermite,
                StartTime = 0.25f,
                Duration = 1.5f,
                Loop = false,
                Enabled = true,
            };
            rotationTrack.AddRotationKey(0f, Quat.Identity);
            rotationTrack.AddRotationKey(1f, new Quat(0f, 0f, 0.7071068f, 0.7071068f));
            var objectAnimation = new SceneObjectAnimationBuilder
            {
                Node = "mesh_node",
                Position = positionTrack,
                Rotation = rotationTrack,
            };
            entity.ObjectAnimations.Add(objectAnimation);

            var hinge = new SceneConstraintBuilder
            {
                Name = "door_hinge",
                Type = "limited_hinge",
                BodyA = "body",
                BodyB = "body_b_ref",
                PivotNode = "root",
                TwistAxisNode = "mesh_node",
                TwistAxisKind = 2,
                PlaneAxisNode = "root",
                PlaneAxisKind = 1,
                TwistMin = -45f,
                TwistMax = 60f,
                ConeY = 10f,
                ConeZ = 20f,
                MinAngle = -30f,
                MaxAngle = 45f,
                MinRestitution = 0.1f,
                MaxRestitution = 0.9f,
                Damping = 2.5f,
                SpringConstant = 15.5f,
                TwistFreedom = 0.25f,
                ConeFreedom = 0.5f,
                Projection = 0.125f,
                Enabled = true,
            };
            entity.Constraints.Add(hinge);
            var fixedJoint = new SceneConstraintBuilder
            {
                Name = "static_anchor",
                Type = "fixed",
                BodyA = string.Empty,
                BodyB = "body",
                PivotNode = "root",
                TwistAxisNode = string.Empty,
                PlaneAxisNode = string.Empty,
                Enabled = false,
            };
            entity.Constraints.Add(fixedJoint);

            var inlineGeometry = new ModelBuilder { Name = "scene_inline", HasBones = true };
            inlineGeometry.AddVertex(new Vec3(0f, 0f, 0f), new Vec3(0f, 0f, 1f), new Vec2(0f, 0f));
            inlineGeometry.AddVertex(new Vec3(1f, 0f, 0f), new Vec3(0f, 0f, 1f), new Vec2(1f, 0f));
            inlineGeometry.AddVertex(new Vec3(0f, 1f, 0f), new Vec3(0f, 0f, 1f), new Vec2(0f, 1f));
            inlineGeometry.Binormals.Add(new Vec3(0f, 1f, 0f));
            inlineGeometry.Binormals.Add(new Vec3(0f, 1f, 0f));
            inlineGeometry.Binormals.Add(new Vec3(0f, -1f, 0f));
            inlineGeometry.Tangents.Add(new Vec3(1f, 0f, 0f));
            inlineGeometry.Tangents.Add(new Vec3(0f, 1f, 0f));
            inlineGeometry.Tangents.Add(new Vec3(1f, 0f, 0f));
            inlineGeometry.BlendIndices.Add(new BlendIndex4(0, 1, 0, 0));
            inlineGeometry.BlendIndices.Add(new BlendIndex4(1, 0, 0, 0));
            inlineGeometry.BlendIndices.Add(new BlendIndex4(0, 1, 0, 0));
            inlineGeometry.BlendWeights.Add(new BlendWeight4(0.5f, 0.5f, 0f, 0f));
            inlineGeometry.BlendWeights.Add(new BlendWeight4(1f, 0f, 0f, 0f));
            inlineGeometry.BlendWeights.Add(new BlendWeight4(0.25f, 0.75f, 0f, 0f));
            inlineGeometry.AddTriangle(0, 1, 2);

            var mesh = new SceneMeshBuilder
            {
                Node = "mesh_node",
                Resource = BuiltModelPath,
                SectionIndex = 2,
                Geometry = inlineGeometry,
                LodGroup = 1,
                MaxDistance = 12f,
                ShadowCaster = true,
            };
            mesh.Local.Position = new Vec3(0f, 0f, 0.5f);
            mesh.AtomMaterials.Add(material);
            mesh.RenderAtoms.Add(new SceneRenderAtom(0, 1, 0, 3, 0));
            mesh.Skin.Active = true;
            mesh.Skin.RootBoneNode = "bone_hips";
            mesh.Skin.BoneNodes.Add("bone_hips");
            mesh.Skin.BoneNodes.Add("bone_spine");
            mesh.Skin.InverseBindPoses.Add(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0f, 0f, 1f,
            });
            mesh.Skin.InverseBindPoses.Add(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                3f, 4f, 5f, 1f,
            });
            mesh.Skin.GlobalSkinTransform = new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0.5f, 0f, 1f,
            };
            mesh.Skin.BoneMappings.Add(new List<uint> { 1, 0 });
            mesh.Skin.BoneMappings.Add(new List<uint> { 0, 1 });
            mesh.Skin.SkinBlend = 0.75f;
            entity.Meshes.Add(mesh);

            entity.Lights.Add(new SceneLightBuilder
            {
                Node = "mesh_node",
                Kind = SceneLightKind.Spot,
                Color = new Vec3(0.25f, 0.5f, 0.75f),
                Multiplier = 3f,
                NearRange = 1f,
                FarRange = 50f,
                SpotAngleStartDeg = 10f,
                SpotAngleEndDeg = 30f,
                Specular = false,
                ShadowCaster = true,
            });

            var collider = new SceneColliderBuilder
            {
                Name = "body",
                AttachNode = "root",
                HasAttachNode = true,
                TemplateName = "prop_body",
                CollisionClass = "rigid",
                CollisionGroup = 2,
                CollidesWithMask = 0x12345678u,
                HasCollisionGroups = true,
                Dynamic = true,
                EditorOnly = true,
                CollidesWithMover = false,
                Friction = 0.8f,
                Restitution = 0.2f,
                LinearDamping = 0.15f,
                AngularDamping = 0.35f,
                GivesStandingVelocity = true,
                TakesMoverForce = true,
                Sweep = true,
                TwoSided = true,
                CollidesWithWheels = false,
                GetStandingWeight = true,
                MinorBody = true,
                Findable = true,
                Editable = true,
                CollidesWithCloth = true,
                Hardware = true,
                Synchronized = false,
                CollisionScriptFilter = 7,
                CollisionScriptQuietTime = 0.125f,
                WindCoefficient = 1.25f,
                WaterDensity = 0.5f,
            };
            collider.RayTypes.Add(0xabcul);
            collider.RemovedRayTypes.Add(0xdeful);
            collider.Shapes.Add(new SceneColliderShapeBuilder
            {
                Shape = SceneColliderShape.Box,
                GeometryNode = "mesh_node",
                Center = new Vec3(0f, 0.25f, 0f),
                HalfExtents = new Vec3(0.5f, 0.75f, 1f),
                Radius = 0.125f,
                HalfHeight = 0.25f,
                Mass = 4f,
            });
            collider.Shapes.Add(new SceneColliderShapeBuilder
            {
                Shape = SceneColliderShape.TriangleMesh,
                GeometryNode = "mesh_node",
                Center = new Vec3(0f, 0.125f, 0f),
                GeometryScale = new Vec3(2f, 2f, 1f),
                Mass = 2.5f,
                Geometry = inlineGeometry,
            });
            var colliderHullGeometry = new ModelBuilder { Name = "collider_hull" };
            colliderHullGeometry.AddVertex(new Vec3(0f, 0f, 0f), new Vec3(0f, 0f, 1f), new Vec2(0f, 0f));
            colliderHullGeometry.AddVertex(new Vec3(1f, 0f, 0f), new Vec3(0f, 0f, 1f), new Vec2(1f, 0f));
            colliderHullGeometry.AddVertex(new Vec3(0f, 1f, 0f), new Vec3(0f, 0f, 1f), new Vec2(0f, 1f));
            colliderHullGeometry.AddVertex(new Vec3(0f, 0f, 1f), new Vec3(0f, 0f, 1f), new Vec2(0f, 0f));
            colliderHullGeometry.AddTriangle(0, 1, 2);
            colliderHullGeometry.AddTriangle(0, 2, 3);
            collider.Shapes.Add(new SceneColliderShapeBuilder
            {
                Shape = SceneColliderShape.ConvexHull,
                GeometryNode = "root",
                Center = new Vec3(0.25f, 0.5f, 0.75f),
                GeometryScale = new Vec3(1.5f, 1f, 1f),
                Mass = 1.5f,
                Geometry = colliderHullGeometry,
            });
            entity.Colliders.Add(collider);

            var resource = scene.Build();
            entity.Position = new Vec3(99f, 99f, 99f);
            material.SetIntensity(99f);
            return resource;
        });

        context.RegisterResourceLoader(ResourceType.Scene, BuiltUnitPath, () =>
        {
            var unit = new SceneBuilder
            {
                Kind = SceneAssetKind.Unit,
                SourcePath = "units/built_unit",
            };
            var entity = unit.AddEntity("built_unit");
            entity.SourcePath = "units/built_unit";
            entity.Position = new Vec3(7f, 8f, 9f);
            entity.HasGraphics = true;
            entity.AnimationStateMachine = "anims/unit_state_machine";
            entity.AnimationDef = "anims/unit_animation_def";
            entity.OrientationNode = "orientation_node";
            entity.SequenceManagerResource = "sequences/unit.seq";
            entity.MaterialConfigResource = "materials/unit.cfg";
            entity.Nodes.Add(new SceneNodeBuilder { Name = "unit_root", ParentIndex = -1 });
            var orientationNode = new SceneNodeBuilder { Name = "orientation_node", ParentIndex = 0 };
            entity.Nodes.Add(orientationNode);
            var unitBone = new SceneNodeBuilder { Name = "unit_bone", ParentIndex = 0 };
            unitBone.Local.Position = new Vec3(0f, 1f, 0f);
            entity.Nodes.Add(unitBone);
            var unitBoneTip = new SceneNodeBuilder { Name = "unit_bone_tip", ParentIndex = 2 };
            unitBoneTip.Local.Position = new Vec3(0f, 1f, 0f);
            entity.Nodes.Add(unitBoneTip);

            var leftBone = new SceneBoneBuilder { Name = "unit_bone", ParentIndex = -1 };
            leftBone.SetLocalTransform(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 1f, 0f, 1f,
            });
            entity.SkeletonBones.Add(leftBone);
            var rightBone = new SceneBoneBuilder { Name = "unit_bone_tip", ParentIndex = 0 };
            rightBone.SetLocalTransform(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 2f, 0f, 1f,
            });
            entity.SkeletonBones.Add(rightBone);

            var visibleGroup = new SceneGraphicGroupBuilder { Name = "unit_visible", Enabled = true };
            visibleGroup.Nodes.Add("unit_root");
            entity.GraphicGroups.Add(visibleGroup);
            var hiddenGroup = new SceneGraphicGroupBuilder { Name = "unit_hidden", Enabled = false };
            hiddenGroup.Nodes.Add("unit_bone");
            entity.GraphicGroups.Add(hiddenGroup);

            var spinGroup = new SceneAnimationGroupBuilder { Name = "unit_spin" };
            spinGroup.Nodes.Add("unit_root");
            entity.AnimationGroups.Add(spinGroup);
            var unitPositionTrack = new AnimationTrackBuilder
            {
                BoneNameHash = 0x0101010102020202ul,
                TargetName = "unit_root.position",
                Interpolation = AnimationInterpolation.Step,
                StartTime = 0f,
                Duration = 2f,
                Loop = false,
                Enabled = true,
            };
            unitPositionTrack.AddPositionKey(0f, new Vec3(0f, 0f, 0f));
            unitPositionTrack.AddPositionKey(2f, new Vec3(1f, 2f, 3f));
            var unitRotationTrack = new AnimationTrackBuilder
            {
                BoneNameHash = 0x0303030304040404ul,
                TargetName = "unit_root.rotation",
                Interpolation = AnimationInterpolation.Linear,
                StartTime = 0f,
                Duration = 2f,
                Loop = true,
                Enabled = false,
            };
            unitRotationTrack.AddRotationKey(0f, Quat.Identity);
            unitRotationTrack.AddRotationKey(2f, new Quat(0f, 0f, 0.7071068f, 0.7071068f));
            var unitAnimation = new SceneObjectAnimationBuilder
            {
                Node = "unit_root",
                Position = unitPositionTrack,
                Rotation = unitRotationTrack,
            };
            entity.ObjectAnimations.Add(unitAnimation);

            var unitConstraint = new SceneConstraintBuilder
            {
                Name = "unit_hinge",
                Type = "ball_and_socket",
                BodyA = "body",
                BodyB = "body_b_ref",
                PivotNode = "unit_root",
                TwistAxisNode = "unit_root",
                TwistAxisKind = 1,
                PlaneAxisNode = "unit_root",
                PlaneAxisKind = 0,
                ConeY = 30f,
                ConeZ = 15f,
                Enabled = true,
            };
            entity.Constraints.Add(unitConstraint);

            // The unit references built model and standalone material resources;
            // nothing inline to decode.
            var unitMesh = new SceneMeshBuilder
            {
                Node = "unit_root",
                Resource = BuiltModelPath,
            };
            // Explicit scene-side atom range must survive model-resource geometry resolution
            // (model atoms are only a fallback when the descriptor has no explicit list).
            unitMesh.RenderAtoms.Add(new SceneRenderAtom
            {
                BaseVertex = 0,
                TriangleCount = 1,
                BaseIndex = 0,
                GeometrySliceLength = 3,
                MaterialId = 0,
            });
            unitMesh.AtomMaterialResources.Add(BuiltMaterialPath);
            unitMesh.Skin.Active = true;
            unitMesh.Skin.RootBoneNode = "unit_bone";
            unitMesh.Skin.BoneNodes.Add("unit_bone");
            unitMesh.Skin.BoneNodes.Add("unit_bone_tip");
            unitMesh.Skin.InverseBindPoses.Add(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0f, 0f, 1f,
            });
            unitMesh.Skin.InverseBindPoses.Add(new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 1f, 0f, 1f,
            });
            unitMesh.Skin.GlobalSkinTransform = new[]
            {
                1f, 0f, 0f, 0f,
                0f, 1f, 0f, 0f,
                0f, 0f, 1f, 0f,
                0f, 0.25f, 0f, 1f,
            };
            unitMesh.Skin.BoneMappings.Add(new List<uint> { 1, 0 });
            unitMesh.Skin.BoneMappings.Add(new List<uint> { 0, 1 });
            unitMesh.Skin.SkinBlend = 0.5f;
            entity.Meshes.Add(unitMesh);
            var resource = unit.Build();
            entity.Position = new Vec3(99f, 99f, 99f);
            return resource;
        });

        BuiltResourceLoader missing = () => null;
        context.RegisterResourceLoader(ResourceType.Model, BuiltMissingPath, "missing", missing);
        BuiltResourceLoader error = () => throw new InvalidOperationException("fixture resource error");
        context.RegisterResourceLoader(ResourceType.Model, BuiltErrorPath, "error", error);
        BuiltResourceLoader mismatch = () =>
            new TextureBuilder { Width = 1, Height = 1, Format = "r8" }
                .SetPixels(new byte[] { 7 }).Build();
        context.RegisterResourceLoader(ResourceType.Model, BuiltMismatchPath, "mismatch", mismatch);
        // Canonical-extension entries exercised through CSharpResourceBridge::resolve(...).
        context.RegisterResourceLoader(ResourceType.Model, BuiltModelMissingPath, "model", missing);
        context.RegisterResourceLoader(ResourceType.Model, BuiltModelErrorPath, "model", error);
        context.RegisterResourceLoader(ResourceType.Model, BuiltModelMismatchPath, "model", mismatch);

        Engine.Log("mount mounted");
        Engine.Log($"loaders {MountDiagnostics.LoaderCount}/{MountDiagnostics.BuiltLoaderCount}/{MountDiagnostics.TrackedLoaderCount}");
    }

    public override void Unmount()
    {
        Engine.Log("mount unmounted");
    }
}
