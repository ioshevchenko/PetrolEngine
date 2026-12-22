using Petrol;

namespace Petrol.SceneTestMode;

public sealed class ButtonComponent : Component
{
    public event Action? OnPressed;
    public string Label { get; set; } = string.Empty;
    public bool HasSubscribers => OnPressed is not null;
    public void Press() => OnPressed?.Invoke();
}

public sealed class DoorComponent : Component
{
    public float OpenAngle { get; set; }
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
    public string Label { get; set; } = string.Empty;
    public bool Enabled { get; set; }
    public int Count { get; set; }
    public float Delay { get; set; }
    public Vec3 Offset { get; set; }
    public bool Subscribed { get; private set; }

    public override void OnStart()
    {
        var button = ButtonEntity?.GetComponent<ButtonComponent>()
            ?? throw new InvalidOperationException("Controller cannot resolve button entity.");
        var door = DoorEntity?.GetComponent<DoorComponent>()
            ?? throw new InvalidOperationException("Controller cannot resolve door entity.");
        button.OnPressed += () => SceneInstance!.Schedule(Delay, door.Open);
        Subscribed = true;
    }
}

public sealed class TriggerProbeComponent : Component, ITriggerListener
{
    public int Enters { get; private set; }
    public int Exits { get; private set; }
    public GameObject? LastOther { get; private set; }

    public void OnTriggerEnter(GameObject other)
    {
        Enters++;
        LastOther = other;
    }

    public void OnTriggerExit(GameObject other)
    {
        Exits++;
        LastOther = other;
    }
}

public sealed class InteractableProbeComponent : Component, IInteractable
{
    public int InteractCount { get; private set; }
    public GameObject? LastActivator { get; private set; }

    public void Interact(GameObject? activator)
    {
        InteractCount++;
        LastActivator = activator;
    }
}

public sealed class FeatureComponent : Component
{
    [Property] public string Label { get; set; } = string.Empty;
    [Property("customName")] public int Count { get; set; }
    [Property] public long Big { get; set; }
    [Property] public float Speed { get; set; }
    [Property] public bool Active { get; set; }
    [Property] public Vec3 Offset { get; set; }
    [Property] public GameObject? Target { get; set; }
    public string ConfiguredLabel { get; private set; } = string.Empty;
    public int EnabledEvents { get; private set; }
    public int DisabledEvents { get; private set; }
    public int StartEvents { get; private set; }
    public int UpdateTicks { get; private set; }
    public int FixedTicks { get; private set; }

    public override void OnEnabled() => EnabledEvents++;
    public override void OnDisabled() => DisabledEvents++;

    public override void OnStart()
    {
        StartEvents++;
        ConfiguredLabel = Label + "|manual";
    }

    public override void OnUpdate(float dt) => UpdateTicks++;
    public override void OnFixedUpdate(float dt) => FixedTicks++;
}

public sealed class PrefabProbeComponent : Component
{
    public string Label { get; set; } = string.Empty;
    public int Value { get; set; }
    public bool Started { get; private set; }
    public int StartCount { get; private set; }

    public override void OnStart()
    {
        Started = true;
        StartCount++;
    }
}

public sealed class SceneTestMode : GameMode
{
    private const string ScenePath = "mount://scene-fixture/built/button_door";
    private const float Tick = 1f / 16f;
    private const int HalfSecondTicks = 8;

    private int _phase;
    private int _elapsedTicks;
    private int _waitTicks;
    private bool _done;
    private SceneInstance? _a;
    private SceneInstance? _b;
    private SceneInstance? _c;
    private SceneInstance? _physics;
    private ButtonComponent? _buttonB;
    private DoorComponent? _doorA;
    private DoorComponent? _doorB;
    private DoorComponent? _doorC;
    private GameObject? _physicsFloor;
    private GameObject? _staticBox;
    private GameObject? _kinematicDoor;
    private GameObject? _triggerZone;
    private GameObject? _triggerMover;
    private GameObject? _interactButton;
    private TriggerProbeComponent? _triggerProbe;
    private InteractableProbeComponent? _interactable;
    private int _physicsWait;
    private int _destroyEnters;
    private int _destroyExits;
    private int _featureWait;
    private int _featureTicksAtDisable;
    private SceneInstance? _feature;
    private FeatureComponent? _featureComponent;
    private GameObject? _featureParent;
    private GameObject? _featureChild;
    private TimeSince _stageSince;
    private TimeUntil _stageUntil;

    public override void OnStart()
    {
        ComponentRegistry.Register<ButtonComponent>("test.button",
            (component, reader) => component.Label = reader.GetString("label"));
        ComponentRegistry.Register<DoorComponent>("test.door",
            (component, reader) => component.OpenAngle = reader.GetFloat("openAngle"));
        ComponentRegistry.Register<ControllerComponent>("test.controller", (component, reader) =>
        {
            component.ButtonEntity = reader.GetEntity("button");
            component.DoorEntity = reader.GetEntity("door");
            component.Label = reader.GetString("label");
            component.Enabled = reader.GetBool("enabled");
            component.Count = reader.GetInt("count");
            component.Delay = reader.GetFloat("delay");
            component.Offset = reader.GetVec3("offset");
        });
        ComponentRegistry.Register<TriggerProbeComponent>("test.trigger_listener");
        ComponentRegistry.Register<InteractableProbeComponent>("test.interactable");
        ComponentRegistry.Register<PrefabProbeComponent>("test.prefab_probe", (component, reader) =>
        {
            component.Label = reader.GetString("label");
            component.Value = reader.GetInt("value");
        });
        ComponentRegistry.Register<FeatureComponent>("test.feature", (component, reader) =>
        {
            // Manual configure runs after [Property] auto-fill and may override/supplement it.
            if (reader.Has("label"))
                component.Label = reader.GetString("label") + "|configured";
        });
        Engine.Log("scene test mode start");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
            Engine.Log($"FAIL: {message}");
    }

    public override void OnUpdate(float dt)
    {
        if (_done) return;
        Check(MathF.Abs(dt - Tick) < 1e-6f, $"unexpected dt {dt}");
        switch (_phase)
        {
        case 0:
            SetupPhase();
            return;
        case 1:
            if (++_elapsedTicks < HalfSecondTicks)
            {
                Check(!_doorA!.IsOpen && !_doorB!.IsOpen,
                    $"test1 door opened early at tick {_elapsedTicks}");
                return;
            }
            Check(_doorA!.IsOpen && _doorA.OpenCount == 1,
                "test1 door did not open at exactly 0.5s");
            Check(!_doorB!.IsOpen && _doorB.OpenCount == 0,
                "test2 instance B door opened from A press");
            Engine.Log("scene test1 pass");
            _buttonB!.Press();
            _phase = 2;
            _elapsedTicks = 0;
            return;
        case 2:
            if (++_elapsedTicks < HalfSecondTicks)
            {
                Check(_doorA!.IsOpen, "test2 instance A door closed unexpectedly");
                Check(!_doorB!.IsOpen, $"test2 instance B opened early at tick {_elapsedTicks}");
                return;
            }
            Check(_doorA!.IsOpen && _doorA.OpenCount == 1, "test2 instance A changed");
            Check(_doorB!.IsOpen && _doorB.OpenCount == 1, "test2 instance B did not open");
            Engine.Log("scene test2 pass");
            BeginCancelPhase();
            return;
        case 3:
            ++_elapsedTicks;
            Check(!_doorC!.IsOpen, "test4 cancelled door opened before destroy");
            _c!.Destroy();
            Check(!_c.IsAlive, "test4 instance still alive after Destroy");
            Check(_c.FindByLocalId(3) is null, "test4 localId map not released");
            Check(_c.Objects.Count == 0, "test4 objects list not released");
            _phase = 4;
            _waitTicks = 0;
            return;
        case 4:
            if (++_waitTicks < HalfSecondTicks + 2)
            {
                Check(_doorC!.OpenCount == 0, "test4 cancelled timer fired after Destroy");
                return;
            }
            Check(_doorC!.OpenCount == 0, "test4 delayed timer fired after Destroy");
            Engine.Log("scene test4 pass");
            BeginPhysicsSuite();
            return;
        case 10:
            if (++_physicsWait < 3) return;
            Check((float)_stageSince > 0.1f, $"TimeSince did not advance: {(float)_stageSince}");
            Check((bool)_stageUntil, "TimeUntil did not expire");
            Check(_triggerProbe!.Enters == 1, $"trigger enter count {_triggerProbe.Enters}");
            Check(_triggerProbe.Exits == 0, $"trigger exit count {_triggerProbe.Exits}");
            Check(_triggerProbe.LastOther == _triggerMover, "trigger enter reported wrong object");
            _triggerMover!.MoveKinematic(new Vec3(0f, -400f, 50f), Quat.Identity, 0.1f);
            _phase = 11;
            _physicsWait = 0;
            return;
        case 11:
            if (++_physicsWait < 4) return;
            Check(_triggerProbe!.Enters == 1, $"trigger enter fired again: {_triggerProbe.Enters}");
            Check(_triggerProbe.Exits == 1, $"trigger exit count {_triggerProbe.Exits}");
            Check(_triggerProbe.LastOther == _triggerMover, "trigger exit reported wrong object");
            _triggerMover!.MoveKinematic(new Vec3(0f, -200f, 50f), Quat.Identity, 0.1f);
            _phase = 12;
            _physicsWait = 0;
            return;
        case 12:
            if (++_physicsWait < 3) return;
            Check(_triggerProbe!.Enters == 2, $"second trigger enter count {_triggerProbe.Enters}");
            _destroyEnters = _triggerProbe.Enters;
            _destroyExits = _triggerProbe.Exits;
            _physics!.Destroy();
            Check(!_physics.IsAlive, "physics instance still alive after Destroy");
            _phase = 13;
            _physicsWait = 0;
            return;
        case 13:
            if (++_physicsWait < 4) return;
            Check(_triggerProbe!.Enters == _destroyEnters,
                "trigger enter fired after SceneInstance.Destroy");
            Check(_triggerProbe.Exits == _destroyExits,
                "trigger exit fired after SceneInstance.Destroy");
            Engine.Log("scene physics pass");
            _physics = null;
            BeginFeatureSuite();
            return;
        case 20:
            if (++_featureWait < 8) return;
            Check(_featureComponent!.UpdateTicks == 0 && _featureComponent.FixedTicks == 0,
                $"disabled component kept ticking (update={_featureComponent.UpdateTicks}, fixed={_featureComponent.FixedTicks})");
            Check(_featureComponent.DisabledEvents == 1,
                $"OnDisabled count {_featureComponent.DisabledEvents}");
            _featureComponent.Enabled = true;
            Check(_featureComponent.EnabledEvents == 2,
                $"OnEnabled count after re-enable {_featureComponent.EnabledEvents}");
            _featureWait = 0;
            _phase = 21;
            return;
        case 21:
            if (++_featureWait < 8) return;
            Check(_featureComponent!.UpdateTicks > 0, "enabled component did not receive OnUpdate");
            Check(_featureComponent.FixedTicks > 0, "enabled component did not receive OnFixedUpdate");
            Engine.Log("scene feature pass");
            _feature?.Destroy();
            _feature = null;
            FinishSuite();
            return;
        default:
            return;
        }
    }

    private static bool Near(Vec3 a, Vec3 b, float eps = 0.05f) =>
        MathF.Abs(a.X - b.X) <= eps && MathF.Abs(a.Y - b.Y) <= eps &&
        MathF.Abs(a.Z - b.Z) <= eps;

    private void BeginPhysicsSuite()
    {
        _physics = Scene.Instantiate("mount://scene-fixture/built/physics_lab");
        Check(_physics is not null, "physics Instantiate returned null");
        if (_physics is null) { FinishSuite(); return; }
        Check(_physics.Objects.Count == 6, $"expected six physics objects, got {_physics.Objects.Count}");
        _physicsFloor = _physics.FindByLocalId(1);
        _staticBox = _physics.FindByLocalId(2);
        _kinematicDoor = _physics.FindByLocalId(3);
        _triggerZone = _physics.FindByLocalId(4);
        _triggerMover = _physics.FindByLocalId(5);
        _interactButton = _physics.FindByLocalId(6);
        _triggerProbe = _triggerZone?.GetComponent<TriggerProbeComponent>();
        _interactable = _interactButton?.GetComponent<InteractableProbeComponent>();
        Check(_physicsFloor is not null && _staticBox is not null && _kinematicDoor is not null &&
              _triggerZone is not null && _triggerMover is not null && _interactButton is not null,
            "physics entities missing");
        Check(_triggerProbe is not null && _interactable is not null,
            "physics components missing");
        if (_physicsFloor is null || _staticBox is null || _kinematicDoor is null ||
            _triggerZone is null || _triggerMover is null || _interactButton is null ||
            _triggerProbe is null || _interactable is null)
        {
            FinishSuite();
            return;
        }

        var hitStatic = Physics.Raycast(new Vec3(100f, -200f, 50f), new Vec3(0f, 1f, 0f), 500f);
        Check(hitStatic is not null, "static raycast missed");
        if (hitStatic is { } staticHit)
        {
            Check(staticHit.GameObject == _staticBox, "static raycast hit wrong GameObject");
            Check(Near(staticHit.Point, new Vec3(100f, -25f, 50f)),
                $"static raycast point {staticHit.Point}");
            Check(Near(staticHit.Normal, new Vec3(0f, -1f, 0f)),
                $"static raycast normal {staticHit.Normal}");
            Check(MathF.Abs(staticHit.Distance - 175f) <= 0.05f,
                $"static raycast distance {staticHit.Distance}");
            Check(staticHit.BodyId != 0, "static raycast returned an invalid body id");
        }

        var hitKinematic = Physics.Raycast(new Vec3(0f, 0f, 50f), new Vec3(0f, 1f, 0f), 500f);
        Check(hitKinematic is not null && hitKinematic.Value.GameObject == _kinematicDoor,
            "kinematic raycast missed the door");
        if (hitKinematic is { } kinematicHit)
        {
            Check(Near(kinematicHit.Point, new Vec3(0f, 70f, 50f)),
                $"kinematic raycast point {kinematicHit.Point}");
            Check(MathF.Abs(kinematicHit.Distance - 70f) <= 0.05f,
                $"kinematic raycast distance {kinematicHit.Distance}");
        }
        Check(Physics.Raycast(new Vec3(500f, 500f, 500f), new Vec3(0f, 0f, 1f), 100f) is null,
            "miss raycast returned a hit");

        var inside = Physics.OverlapBox(new Vec3(100f, 0f, 50f), new Vec3(30f, 30f, 30f), Quat.Identity);
        Check(inside.Contains(_staticBox), "OverlapBox missed the static box inside");
        Check(inside.Count == inside.Distinct().Count(), "OverlapBox returned duplicate objects");
        var outside = Physics.OverlapBox(new Vec3(300f, 0f, 50f), new Vec3(10f, 10f, 10f), Quat.Identity);
        Check(!outside.Contains(_staticBox), "OverlapBox found the outside box");
        Check(outside.Count == 0, $"OverlapBox outside count was {outside.Count}");

        Check(Scene.TryInteract(new Vec3(0f, 200f, 50f), new Vec3(0f, 1f, 0f), 200f, _physicsFloor),
            "TryInteract failed to hit the button");
        Check(_interactable.InteractCount == 1, "IInteractable.Interact was not invoked");
        Check(_interactable.LastActivator == _physicsFloor, "Interact activator mismatch");
        Check(!Scene.TryInteract(new Vec3(500f, 500f, 500f), new Vec3(0f, 0f, 1f), 10f, _physicsFloor),
            "TryInteract succeeded on a miss");
        Check(_interactable.InteractCount == 1, "Interact fired on a miss");

        var doorBefore = Physics.Raycast(new Vec3(0f, 0f, 50f), new Vec3(0f, 1f, 0f), 300f);
        Check(doorBefore is not null && doorBefore.Value.GameObject == _kinematicDoor,
            "door raycast did not hit before MoveKinematic");
        var newDoorPosition = new Vec3(250f, 100f, 50f);
        _kinematicDoor.MoveKinematic(newDoorPosition, Quat.Identity, 0.1f);
        Check(Near(_kinematicDoor.Transform.Position, newDoorPosition),
            "MoveKinematic did not update the GameObject transform");
        var doorOld = Physics.Raycast(new Vec3(0f, 0f, 50f), new Vec3(0f, 1f, 0f), 300f);
        Check(doorOld is null || doorOld.Value.GameObject != _kinematicDoor,
            "MoveKinematic left the collider at the old position");
        var doorNew = Physics.Raycast(new Vec3(250f, 0f, 50f), new Vec3(0f, 1f, 0f), 300f);
        Check(doorNew is not null && doorNew.Value.GameObject == _kinematicDoor,
            "MoveKinematic did not move the collider to the new position");
        if (doorNew is { } movedHit)
        {
            Check(Near(movedHit.Point, new Vec3(250f, 70f, 50f)),
                $"moved door raycast point {movedHit.Point}");
        }

        // Stage 3: prefabs (nested expansion, overrides, deferred activation, cycle guard),
        // tags + fluent trace filtering, and game-time value types.
        var leaf = Scene.Instantiate("mount://scene-fixture/built/prefab_leaf",
            new InstantiateOptions
            {
                Position = new Vec3(1f, 2f, 3f),
                StartEnabled = false,
            });
        Check(leaf is not null, "prefab Instantiate returned null");
        if (leaf is not null)
        {
            Check(leaf.Objects.Count == 2, $"expected two prefab objects, got {leaf.Objects.Count}");
            var rootProbe = leaf.Objects[0].GetComponent<PrefabProbeComponent>();
            Check(rootProbe is not null && !rootProbe.Started,
                "prefab OnStart fired before Activate");
            Check(Near(leaf.Objects[0].Transform.Position, new Vec3(1f, 2f, 3f)),
                "prefab Position option not applied");
            leaf.Activate();
            Check(rootProbe is { Started: true, StartCount: 1 },
                "prefab OnStart did not run on Activate");
        }

        var nested = Scene.Instantiate("mount://scene-fixture/built/prefab_scene",
            new InstantiateOptions
            {
                Position = new Vec3(0f, 5f, 0f),
                Overrides = new Dictionary<string, object>
                {
                    ["label"] = "option_override",
                },
            });
        Check(nested is not null, "nested prefab Instantiate returned null");
        if (nested is not null)
        {
            Check(nested.Objects.Count == 3,
                $"expected three nested prefab objects, got {nested.Objects.Count}");
            var probes = nested.Objects.Select(obj => obj.GetComponent<PrefabProbeComponent>())
                .Where(probe => probe is not null).Cast<PrefabProbeComponent>().ToArray();
            Check(probes.Length == 3, $"expected three prefab probes, got {probes.Length}");
            Check(probes.All(probe => probe.Label == "option_override"),
                "InstantiateOptions.Overrides did not apply to nested prefab components");
            Check(probes.Any(probe => probe.Value == 10) &&
                  probes.Any(probe => probe.Value == 1) &&
                  probes.Any(probe => probe.Value == 2),
                "nested prefab LocalIds/components were not preserved");
        }

        var cycleFailed = false;
        try
        {
            Scene.Instantiate("mount://scene-fixture/built/prefab_cycle_a");
        }
        catch (InvalidOperationException)
        {
            cycleFailed = true;
        }
        Check(cycleFailed, "prefab cycle was not reported as a controlled error");

        _triggerMover.Tags.Add("player");
        _interactButton!.Tags.Add("solid");
        var filtered = Physics.Trace.Ray(new Vec3(0f, 0f, 50f), new Vec3(0f, 500f, 50f))
            .WithAnyTags("solid")
            .WithoutTags("player")
            .Ignore(_kinematicDoor!)
            .Run();
        Check(filtered is not null && filtered.Value.GameObject == _interactButton,
            "Physics.Trace did not filter ignored/tagged hits and continue to the next object");

        _stageSince = Time.Now;
        _stageUntil = Time.Now + 0.1f;

        _triggerMover.MoveKinematic(new Vec3(0f, -200f, 50f), Quat.Identity, 0.1f);
        _phase = 10;
        _physicsWait = 0;
    }

    private void BeginFeatureSuite()
    {
        _feature = Scene.Instantiate("mount://scene-fixture/built/feature_test");
        Check(_feature is not null, "feature Instantiate returned null");
        if (_feature is null) { FinishSuite(); return; }
        _featureParent = _feature.FindByLocalId(1);
        _featureChild = _feature.FindByLocalId(2);
        _featureComponent = _featureChild?.GetComponent<FeatureComponent>();
        Check(_featureParent is not null && _featureChild is not null && _featureComponent is not null,
            "feature entities/components missing");
        if (_featureParent is null || _featureChild is null || _featureComponent is null)
        {
            _feature.Destroy();
            FinishSuite();
            return;
        }

        // [Property] auto-fill (including PropertyAttribute.Name and entity references).
        var component = _featureComponent;
        Check(component.Label == "from_scene|configured", $"feature label '{component.Label}'");
        Check(component.ConfiguredLabel == "from_scene|configured|manual",
            $"manual configure order '{component.ConfiguredLabel}'");
        Check(component.Count == 5, $"attribute-name property count {component.Count}");
        Check(component.Big == 12345678901L, $"long property {component.Big}");
        Check(MathF.Abs(component.Speed - 2.5f) < 1e-6f, $"float property {component.Speed}");
        Check(component.Active, "bool property not applied");
        Check(component.Offset == new Vec3(1f, 2f, 3f), $"Vec3 property {component.Offset}");
        Check(component.Target == _featureParent, "GameObject? property entity ref mismatch");

        // Overrides (case-insensitive) take priority over scene property values.
        var overridden = Scene.Instantiate("mount://scene-fixture/built/feature_test",
            new InstantiateOptions
            {
                Overrides = new Dictionary<string, object>
                {
                    ["LABEL"] = "override_label",
                },
            });
        Check(overridden is not null, "override Instantiate returned null");
        if (overridden is not null)
        {
            var overriddenComponent = overridden.FindByLocalId(2)?.GetComponent<FeatureComponent>();
            Check(overriddenComponent is not null &&
                  overriddenComponent.Label == "override_label|configured" &&
                  overriddenComponent.ConfiguredLabel == "override_label|configured|manual",
                "Overrides did not take priority before manual configure");
            overridden.Destroy();
        }

        // Enabled lifecycle: OnEnabled before OnStart at Activate, toggles fire callbacks.
        Check(component.EnabledEvents == 1, $"OnEnabled at activate {component.EnabledEvents}");
        Check(component.StartEvents == 1, $"OnStart at activate {component.StartEvents}");
        Check(component.DisabledEvents == 0, "OnDisabled fired unexpectedly");
        component.Enabled = false;
        _featureTicksAtDisable = component.UpdateTicks + component.FixedTicks;

        // Hierarchy parent/children and local transforms.
        Check(_featureChild.Parent == _featureParent, "parent localId was not bound to GameObject.Parent");
        Check(_featureParent.Children.Contains(_featureChild), "parent Children missing child");
        Check(Near(_featureChild.Transform.Position, new Vec3(12f, 0f, 0f)),
            $"child world position {_featureChild.Transform.Position}");
        Check(Near(_featureChild.Transform.LocalPosition, new Vec3(2f, 0f, 0f)),
            $"child local position {_featureChild.Transform.LocalPosition}");
        Check(Near(_featureParent.Transform.LocalPosition, new Vec3(10f, 0f, 0f)),
            $"root local position {_featureParent.Transform.LocalPosition}");
        Check(NearRot(_featureChild.Transform.LocalRotation, Quat.Identity),
            "child local rotation changed");

        // Cycle protection.
        _featureParent.Parent = _featureChild;
        Check(_featureParent.Parent is null, "parent cycle was allowed");

        // Parent MoveKinematic propagates to world transform and child kinematic body.
        var rotation = new Quat(0f, 0f, MathF.Sin(MathF.PI / 4f), MathF.Cos(MathF.PI / 4f));
        _featureParent.MoveKinematic(new Vec3(20f, 0f, 0f), rotation, 0.1f);
        Check(Near(_featureChild.Transform.Position, new Vec3(20f, 2f, 0f)),
            $"child did not follow parent MoveKinematic: {_featureChild.Transform.Position}");
        Check(Near(_featureChild.Transform.LocalPosition, new Vec3(2f, 0f, 0f)),
            $"child local position drifted after parent move: {_featureChild.Transform.LocalPosition}");
        Check(NearRot(_featureChild.Transform.Rotation, rotation),
            $"child rotation did not follow parent: {_featureChild.Transform.Rotation}");
        var childHit = Physics.Raycast(new Vec3(20f, 2f, -100f), new Vec3(0f, 0f, 1f), 300f);
        Check(childHit is not null && childHit.Value.GameObject == _featureChild,
            "child kinematic body did not follow parent MoveKinematic");

        _phase = 20;
        _featureWait = 0;
    }

    private static bool NearRot(Quat a, Quat b, float eps = 0.01f)
    {
        var dot = MathF.Abs(a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W);
        return MathF.Abs(1f - dot) <= eps;
    }

    private void FinishSuite()
    {
        RepeatReloadPhase();
        if (!_done) Engine.Log("scene test5 pass");
        Check(ComponentRegistry.IsRegistered("test.mount_component"),
            "mount component registration missing before Unmount");
        if (Mounts.Disable("scene-fixture"))
        {
            Check(!ComponentRegistry.IsRegistered("test.mount_component"),
                "mount component registration survived Unmount");
            Engine.Log("scene unmount pass");
        }
        else
        {
            Engine.Log("FAIL: could not disable scene-fixture mount");
        }
        _done = true;
        Engine.Log("scene tests passed");
    }

    private void SetupPhase()
    {
        _a = Scene.Instantiate(ScenePath);
        _b = Scene.Instantiate(ScenePath);
        Check(_a is not null && _b is not null, "test1 Instantiate returned null");
        if (_a is null || _b is null) { _done = true; return; }
        Check(_a.Objects.Count == 4, "expected four scene objects");
        Check(_a.FindByLocalId(1) is not null && _a.FindByLocalId(2) is not null &&
              _a.FindByLocalId(3) is not null && _a.FindByLocalId(4) is not null,
            "LocalId map incomplete");

        var controllerA = _a.FindByLocalId(1)?.GetComponent<ControllerComponent>();
        var buttonA = _a.FindByLocalId(2)?.GetComponent<ButtonComponent>();
        _doorA = _a.FindByLocalId(3)?.GetComponent<DoorComponent>();
        var floorA = _a.FindByLocalId(4);
        Check(controllerA is not null, "controller component missing");
        Check(buttonA is not null && _doorA is not null && floorA is not null,
            "button/door/floor components missing");
        Check(floorA?.GetComponent<Component>() is not null,
            "mount-registered component factory did not create floor component");
        Check(controllerA is not null && controllerA.Label == "main" && controllerA.Enabled &&
              controllerA.Count == 7 && MathF.Abs(controllerA.Delay - 0.5f) < 1e-6f &&
              controllerA.Offset == new Vec3(1f, 2f, 3f),
            "typed component properties did not round-trip");
        Check(controllerA is not null && controllerA.Subscribed,
            "controller OnStart did not subscribe to button event");
        Check(buttonA is not null && buttonA.Label == "door_button" && buttonA.HasSubscribers,
            "delayed OnStart did not resolve button/door via EntityRef and subscribe");
        Check(_doorA is not null && MathF.Abs(_doorA.OpenAngle - 90f) < 1e-6f,
            "door float property did not round-trip");

        _buttonB = _b.FindByLocalId(2)?.GetComponent<ButtonComponent>();
        _doorB = _b.FindByLocalId(3)?.GetComponent<DoorComponent>();
        Check(_buttonB is not null && _doorB is not null && _buttonB.HasSubscribers,
            "second instance components not ready");
        if (buttonA is not null && _doorA is not null)
        {
            buttonA.Press();
            Check(!_doorA.IsOpen, "test1 door opened synchronously on press");
        }
        _phase = 1;
        _elapsedTicks = 0;
    }

    private void BeginCancelPhase()
    {
        _c = Scene.Instantiate(ScenePath);
        Check(_c is not null, "test4 Instantiate returned null");
        if (_c is null) { _done = true; return; }
        var buttonC = _c.FindByLocalId(2)?.GetComponent<ButtonComponent>();
        _doorC = _c.FindByLocalId(3)?.GetComponent<DoorComponent>();
        Check(buttonC is not null && _doorC is not null && buttonC.HasSubscribers,
            "test4 components missing");
        buttonC?.Press();
        _phase = 3;
        _elapsedTicks = 0;
    }

    private void RepeatReloadPhase()
    {
        var first = Scene.Instantiate(ScenePath);
        Check(first is not null && first.IsAlive && first.Objects.Count == 4,
            "test5 first Instantiate failed");
        first?.Destroy();
        Check(first is null || !first.IsAlive, "test5 first instance still alive");
        var second = Scene.Instantiate(ScenePath);
        Check(second is not null && second.IsAlive && second.Objects.Count == 4,
            "test5 reload Instantiate failed");
        Check(second?.FindByLocalId(3)?.GetComponent<DoorComponent>() is not null,
            "test5 reload component missing");
        var handle = second?.Schedule(0.5f, static () => { });
        Check(handle is { IsActive: true }, "test5 schedule handle not active");
        handle?.Cancel();
        Check(handle is not { IsActive: true }, "test5 schedule handle did not cancel");
        second?.Destroy();
        Check(second is null || !second.IsAlive, "test5 second instance still alive");
        _a?.Destroy();
        _b?.Destroy();
        Check(_a is null || !_a.IsAlive, "test2 cleanup A failed");
        Check(_b is null || !_b.IsAlive, "test2 cleanup B failed");
        // Left alive so the native test can trigger sessionReset while a Schedule timer is
        // pending; the timer callback must never fire afterwards.
        var resetInstance = Scene.Instantiate(ScenePath);
        Check(resetInstance is not null && resetInstance.IsAlive,
            "test4 sessionReset Instantiate failed");
        if (resetInstance is not null)
        {
            var resetButton = resetInstance.FindByLocalId(2)?.GetComponent<ButtonComponent>();
            Check(resetButton is not null && resetButton.HasSubscribers,
                "test4 sessionReset components missing");
            resetButton?.Press();
            resetInstance.Schedule(1.0f, () => Engine.Log("FAIL: sessionReset timer fired"));
        }
    }

    public override void OnSessionReset()
    {
        Engine.Log("scene session reset");
    }
}
