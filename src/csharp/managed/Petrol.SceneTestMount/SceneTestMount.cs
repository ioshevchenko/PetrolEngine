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
    }
}
