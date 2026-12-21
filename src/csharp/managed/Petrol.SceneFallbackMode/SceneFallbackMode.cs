using Petrol;

namespace Petrol.SceneFallbackMode;

public sealed class ButtonComponent : Component
{
    public event Action? OnPressed;
    public bool HasSubscribers => OnPressed is not null;
    public void Press() => OnPressed?.Invoke();
}

public sealed class DoorComponent : Component
{
    public bool IsOpen { get; private set; }
    public int OpenCount { get; private set; }
    public void Open()
    {
        IsOpen = true;
        OpenCount++;
    }
}

public sealed class ControllerComponent : Component
{
    public GameObject? ButtonEntity { get; set; }
    public GameObject? DoorEntity { get; set; }
    public float Delay { get; set; }

    public override void OnStart()
    {
        var button = ButtonEntity?.GetComponent<ButtonComponent>()
            ?? throw new InvalidOperationException("fallback: button missing");
        var door = DoorEntity?.GetComponent<DoorComponent>()
            ?? throw new InvalidOperationException("fallback: door missing");
        button.OnPressed += () => SceneInstance!.Schedule(Delay, door.Open);
    }
}

// Loaded without CSharpRuntime / overlay ModeHost: only the native Engine managed-scene
// frame hook drives SceneInstance timers and components (DieselRuntime emulation).
public sealed class SceneFallbackMode : GameMode
{
    public override void OnStart()
    {
        Engine.Log("fallback start");
        ComponentRegistry.Register<ButtonComponent>("test.button");
        ComponentRegistry.Register<DoorComponent>("test.door");
        ComponentRegistry.Register<ControllerComponent>("test.controller", (component, reader) =>
        {
            component.ButtonEntity = reader.GetEntity("button");
            component.DoorEntity = reader.GetEntity("door");
            component.Delay = reader.GetFloat("delay");
        });

        var instance = Scene.Instantiate("mount://scene-fixture/built/button_door");
        if (instance is null)
        {
            Engine.Log("FAIL: fallback Instantiate returned null");
            return;
        }
        var button = instance.FindByLocalId(2)?.GetComponent<ButtonComponent>();
        var door = instance.FindByLocalId(3)?.GetComponent<DoorComponent>();
        if (button is null || door is null || !button.HasSubscribers)
        {
            Engine.Log("FAIL: fallback components missing");
            return;
        }
        button.Press();
        if (door.IsOpen)
            Engine.Log("FAIL: fallback door opened synchronously");
        instance.Schedule(0.375f, () =>
        {
            if (door.IsOpen)
                Engine.Log("FAIL: fallback door opened before 0.5s");
        });
        instance.Schedule(0.75f, () =>
        {
            if (door.IsOpen && door.OpenCount == 1)
                Engine.Log("fallback pass");
            else
                Engine.Log("FAIL: fallback door did not open at 0.5s");
        });
    }

    public override void OnUpdate(float dt) { }
}
