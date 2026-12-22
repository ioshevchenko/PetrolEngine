using Petrol;

namespace Petrol.SceneTestMount;

public sealed class MountFixtureComponent : Component
{
    public string Label { get; set; } = string.Empty;
}

// Purpose-built mount used by csharp_scene_test: registers a component factory and a
// synthetic floor + button + door scene asset with typed component descriptors.
public sealed class SceneTestMount : BaseGameMount
{
    public override string Ident => "scene-fixture";
    public override string Title => "C# Scene Fixture Mount";
    public override bool IsInstalled => true;

    public override void Mount(MountContext context)
    {
        context.RegisterComponent<MountFixtureComponent>("test.mount_component");

        context.RegisterResourceLoader(ResourceType.Scene, "built/button_door", () =>
        {
            var scene = new SceneBuilder
            {
                Kind = SceneAssetKind.Scene,
                SourcePath = "scenes/button_door",
            };
            // Controller is added first so its component is created before button/door
            // components; its OnStart must still resolve both via EntityRef and subscribe.
            var controller = scene.AddEntity("controller");
            var button = scene.AddEntity("button");
            var door = scene.AddEntity("door");
            var floor = scene.AddEntity("floor");
            controller.Position = new Vec3(0f, 0f, 0f);
            button.Position = new Vec3(1f, 0f, 0f);
            door.Position = new Vec3(2f, 0f, 0f);
            floor.Position = new Vec3(0f, -1f, 0f);

            controller.AddComponent("test.controller")
                .Set("button", button)
                .Set("door", door)
                .Set("label", "main")
                .Set("enabled", true)
                .Set("count", 7)
                .Set("delay", 0.5f)
                .Set("offset", new Vec3(1f, 2f, 3f));
            button.AddComponent("test.button")
                .Set("label", "door_button");
            door.AddComponent("test.door")
                .Set("openAngle", 90f);
            floor.AddComponent("test.mount_component")
                .Set("label", "floor");
            return scene.Build();
        });

        context.RegisterResourceLoader(ResourceType.Scene, "built/physics_lab", () =>
        {
            var scene = new SceneBuilder
            {
                Kind = SceneAssetKind.Scene,
            };
            var floor = scene.AddEntity("floor");
            floor.Position = new Vec3(0f, 0f, -10f);
            floor.Colliders.Add(BoxCollider(new Vec3(1000f, 1000f, 10f)));

            var staticBox = scene.AddEntity("static_box");
            staticBox.Position = new Vec3(100f, 0f, 50f);
            staticBox.Colliders.Add(BoxCollider(new Vec3(25f, 25f, 25f)));

            var door = scene.AddEntity("kinematic_door");
            door.Position = new Vec3(0f, 100f, 50f);
            door.Colliders.Add(BoxCollider(new Vec3(10f, 30f, 50f), keyframed: true));

            var trigger = scene.AddEntity("trigger_zone");
            trigger.Position = new Vec3(0f, -200f, 50f);
            trigger.Colliders.Add(BoxCollider(new Vec3(40f, 40f, 50f), isTrigger: true));
            trigger.AddComponent("test.trigger_listener");

            var mover = scene.AddEntity("trigger_mover");
            mover.Position = new Vec3(0f, -400f, 50f);
            mover.Colliders.Add(BoxCollider(new Vec3(10f, 10f, 10f), keyframed: true));

            var button = scene.AddEntity("interact_button");
            button.Position = new Vec3(0f, 300f, 50f);
            button.Colliders.Add(BoxCollider(new Vec3(20f, 20f, 20f)));
            button.AddComponent("test.interactable");
            return scene.Build();
        });

        context.RegisterResourceLoader(ResourceType.Prefab, "built/prefab_leaf", () =>
        {
            var prefab = new PrefabBuilder { Title = "Probe Leaf", Group = "Tests" };
            prefab.Root.AddComponent("test.prefab_probe")
                .Set("label", "leaf")
                .Set("value", 1);
            var child = prefab.AddChild("child");
            child.LocalId = 2;
            child.AddComponent("test.prefab_probe")
                .Set("label", "child")
                .Set("value", 2);
            return prefab.Build();
        });

        context.RegisterResourceLoader(ResourceType.Prefab, "built/prefab_nested", () =>
        {
            var prefab = new PrefabBuilder { Title = "Probe Nested", Group = "Tests" };
            prefab.Root.AddComponent("test.prefab_probe")
                .Set("label", "nested")
                .Set("value", 10);
            var leaf = prefab.AddChild("leaf");
            leaf.SetPrefab("built/prefab_leaf").Override("label", "nested_leaf");
            return prefab.Build();
        });

        context.RegisterResourceLoader(ResourceType.Prefab, "built/prefab_cycle_a", () =>
        {
            var prefab = new PrefabBuilder { Title = "Cycle A" };
            prefab.Root.SetPrefab("built/prefab_cycle_b");
            return prefab.Build();
        });

        context.RegisterResourceLoader(ResourceType.Prefab, "built/prefab_cycle_b", () =>
        {
            var prefab = new PrefabBuilder { Title = "Cycle B" };
            prefab.Root.SetPrefab("built/prefab_cycle_a");
            return prefab.Build();
        });

        context.RegisterResourceLoader(ResourceType.Scene, "built/prefab_scene", () =>
        {
            var scene = new SceneBuilder { Kind = SceneAssetKind.Scene };
            var probe = scene.AddEntity("probe");
            probe.Position = new Vec3(10f, 0f, 0f);
            probe.SetPrefab("built/prefab_nested").Override("label", "from_scene");
            return scene.Build();
        });

        context.RegisterResourceLoader(ResourceType.Scene, "built/feature_test", () =>
        {
            var scene = new SceneBuilder { Kind = SceneAssetKind.Scene };
            var parent = scene.AddEntity("parent");
            parent.Position = new Vec3(10f, 0f, 0f);
            var child = scene.AddEntity("child");
            child.Position = new Vec3(12f, 0f, 0f);
            child.SetParent(parent);
            child.Colliders.Add(BoxCollider(new Vec3(5f, 5f, 5f), keyframed: true));
            child.AddComponent("test.feature")
                .Set("label", "from_scene")
                .Set("customName", 5)
                .Set("big", 12345678901L)
                .Set("speed", 2.5f)
                .Set("active", true)
                .Set("offset", new Vec3(1f, 2f, 3f))
                .Set("target", parent);
            return scene.Build();
        });
    }

    private static SceneColliderBuilder BoxCollider(Vec3 halfExtents, bool dynamic = false,
        bool keyframed = false, bool isTrigger = false)
    {
        var collider = new SceneColliderBuilder
        {
            Name = "box",
            Dynamic = dynamic,
            Keyframed = keyframed,
            IsTrigger = isTrigger,
            CollidesWithMover = true,
        };
        collider.Shapes.Add(new SceneColliderShapeBuilder
        {
            Shape = SceneColliderShape.Box,
            HalfExtents = halfExtents,
        });
        return collider;
    }
}
