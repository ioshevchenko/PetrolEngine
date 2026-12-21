using Petrol;

public sealed class TestMode : GameMode
{
    private const string TestRml = """
        <rml>
          <head><style>
            body { width: 320px; height: 180px; }
            #btn { display: block; position: absolute; left: 0px; top: 0px; width: 100px; height: 40px; }
            #label { display: block; width: 120px; height: 32px; }
          </style></head>
          <body><div id="btn">Click</div><div id="label">initial</div></body>
        </rml>
        """;

    private GameObject? _object;
    private static UiDocument? _uiDocument;
    private static UiDocument? _sessionUiDocument;

    public override void OnStart()
    {
        Engine.Log("start");
        if (Scene.Spawn("missing", default) is not null)
            throw new InvalidOperationException("Spawning a missing asset returned an object.");
        var gameObject = _object = SpawnFromTestMount();
        if (gameObject.Name != "fixture" || gameObject.Transform.Position != new Vec3(1, 2, 3) ||
            gameObject.Transform.Rotation != Quat.Identity || !Scene.FindAll().Contains(gameObject))
            throw new InvalidOperationException("Spawned object metadata did not survive interop.");
        gameObject.Transform.Position = new Vec3(4, 5, 6);
        gameObject.Transform.Rotation = new Quat(0, 0, 1, 0);
        if (gameObject.Transform.Position != new Vec3(4, 5, 6) ||
            gameObject.Transform.Rotation != new Quat(0, 0, 1, 0) || gameObject.MeshCount != 0)
            throw new InvalidOperationException("The object's transform or mesh count is incorrect.");
        gameObject.SetNodeVisible("fixture", false);
        if (gameObject.Animator.PlayState("missing") || gameObject.Animator.PlayRedirect("missing") ||
            gameObject.Animator.PlayState(42) || gameObject.Animator.SetVar("missing", 1) ||
            gameObject.Animator.GetStates().Count != 0)
            throw new InvalidOperationException("An animation was reported on an object without a state machine.");

        var nativeObject = Scene.FindAll().SingleOrDefault(obj => obj.Name == "external");
        if (nativeObject is not null)
        {
            if (nativeObject.Transform.Position != new Vec3(7, 8, 9))
                throw new InvalidOperationException("The externally spawned object was not accessible.");
            Engine.Log("found external");
        }

        Camera.SetTransform(new Vec3(8, 9, 10), new Quat(0, 0, 1, 0));
        Camera.SetFov(62);
        var cameraPosition = Camera.GetPosition();
        if (cameraPosition != new Vec3(8, 9, 10) && cameraPosition != default)
            throw new InvalidOperationException("The camera position did not survive interop.");
        if (UI.GetInputMode() != UiInputMode.Passthrough)
            throw new InvalidOperationException("The UI input mode did not start as Passthrough.");
        var component = gameObject.AddComponent<TestComponent>();
        if (gameObject.GetComponent<Component>() != component || component.GameObject != gameObject)
            throw new InvalidOperationException("The component was not registered on its owner.");
        _sessionUiDocument = UI.LoadFromString(TestRml);
        if (_sessionUiDocument is not null)
        {
            UI.SetInputMode(UiInputMode.Interactive);
            if (UI.GetInputMode() != UiInputMode.Interactive)
                throw new InvalidOperationException("The UI input mode could not be changed to Interactive.");
            UI.SetInputMode(UiInputMode.Modal);
            if (UI.GetInputMode() != UiInputMode.Modal)
                throw new InvalidOperationException("The UI input mode could not be changed to Modal.");
            UI.SetInputMode(UiInputMode.Passthrough);
        }
        if (UI.LoadFromString(TestRml) is { } document)
        {
            if (!document.SetText("label", "updated") ||
                !document.SetVisible("label", false) ||
                !document.SetVisible("label", true))
                throw new InvalidOperationException("The UI document could not be updated.");
            document.OnClick("btn", () => Engine.Log("ui click"));
            _uiDocument = document;
        }
        VerifyStorage();
        Engine.Log("native calls passed");
    }

    private static void VerifyStorage()
    {
        const string configPath = "configs/settings.json";
        _ = Storage.Delete(configPath);
        if (Storage.Exists(configPath) || Storage.ReadText(configPath) is not null)
            throw new InvalidOperationException("Storage file should not exist before writing.");

        const string payload = "{\"volume\":0.8}";
        if (!Storage.WriteText(configPath, payload) || !Storage.Exists(configPath) ||
            Storage.ReadText(configPath) != payload)
            throw new InvalidOperationException("Storage round-trip failed.");

        // Path traversal and absolute paths must be rejected by the native host.
        string[] blockedPaths =
        [
            "../escape.txt",
            "configs/../../escape.txt",
            "/etc/passwd",
            "C:/Windows/win.ini",
            "",
        ];
        foreach (var bad in blockedPaths)
        {
            if (Storage.WriteText(bad, "nope") || Storage.Exists(bad) || Storage.ReadBytes(bad) is not null)
                throw new InvalidOperationException($"Storage accepted forbidden path '{bad}'.");
        }

        if (!Storage.Delete(configPath) || Storage.Exists(configPath))
            throw new InvalidOperationException("Storage delete failed.");
    }

    private static GameObject SpawnFromTestMount()
    {
        const string id = "test";
        const string asset = "fixture";
        const string ext = "unit";
        var unmounted = new MountInfo(id, "Fixture \u00e9", true, false);
        var mounts = Mounts.List();
        if (mounts.Length != 1 || mounts[0] != unmounted ||
            !Mounts.IsInstalled(id) || Mounts.IsMounted(id) || Mounts.HasAsset(id, asset, ext) ||
            Mounts.ReadBytes(id, "payload", "bin") is not null ||
            Mounts.ReadBytes("missing", "payload", "bin") is not null ||
            Scene.Spawn(asset, default) is not null)
            throw new InvalidOperationException("The test mount should be installed and initially unmounted.");

        if (!Mounts.Enable(id, priority: 12) || !Mounts.IsMounted(id) ||
            Mounts.List()[0] != (unmounted with { Mounted = true }) || !Mounts.HasAsset(id, asset, ext) ||
            Mounts.HasAsset(id, asset, "model"))
            throw new InvalidOperationException("The enabled mount did not expose its asset.");
        var payload = Mounts.ReadBytes(id, "payload", "bin");
        if (payload is null || !payload.AsSpan().SequenceEqual(new byte[] { 0x00, 0x42, 0xff }) ||
            Mounts.ReadBytes(id, "missing", "bin") is not null ||
            Mounts.ReadBytes(id, "payload", "unit") is not null)
            throw new InvalidOperationException("The enabled mount did not expose its raw bytes.");
        var gameObject = Scene.Spawn(asset, new Vec3(1, 2, 3)) ??
            throw new InvalidOperationException("The mounted asset could not be spawned.");
        var temporary = Scene.Spawn(asset, default)!;
        temporary.Destroy();
        if (temporary.IsAlive || Scene.FindAll().Any(obj => obj.Handle == temporary.Handle))
            throw new InvalidOperationException("Destroy left the object in the scene.");
        if (!Mounts.Disable(id) || Mounts.IsMounted(id) || Mounts.HasAsset(id, asset, ext) ||
            Mounts.ReadBytes(id, "payload", "bin") is not null ||
            Mounts.List()[0] != unmounted || Scene.Spawn(asset, default) is not null)
            throw new InvalidOperationException("The disabled mount still exposes its asset.");
        return gameObject;
    }

    public override void OnFixedUpdate(float fixedDt)
    {
        if (fixedDt != 1f / 60)
            throw new InvalidOperationException("Incorrect fixed timestep.");
        Engine.Log("fixed");
    }

    public override void OnUpdate(float dt)
    {
        if (_uiDocument is { } document)
        {
            _uiDocument = null;
            document.Close();
            if (document.SetText("label", "after close"))
                throw new InvalidOperationException("A closed UI document remained usable.");
        }
        Engine.Log("update");
        if (Input.IsKeyDown("F7")) Engine.Log("down");
        if (Input.IsKeyPressed("F7")) Engine.Log("pressed");
        var delta = Input.GetMouseDelta();
        if (delta == new Vec3(3, -2, 0)) Engine.Log("mouse delta");
        else if (delta != default) throw new InvalidOperationException("Unexpected mouse delta.");
        if (Input.IsKeyPressed("F8")) Engine.RequestReload();
    }

    public override void OnLateUpdate(float dt) => Engine.Log("late");

    public override void OnSessionReset()
    {
        if (_uiDocument is not null)
            throw new InvalidOperationException("The previous session left an open UI document.");
        if (_sessionUiDocument is { } sessionDocument)
        {
            _sessionUiDocument = null;
            if (sessionDocument.SetText("label", "after reset"))
                throw new InvalidOperationException("The session reset did not close the UI document.");
        }
        if (_object is null || _object.IsAlive || _object.Transform.Position != default ||
            _object.GetComponent<TestComponent>() is not null || Scene.FindAll().Any(obj => obj.Handle == _object.Handle))
            throw new InvalidOperationException("An object from the previous session still resolves.");
        Engine.Log("reset");
    }

    public override void OnShutdown()
    {
        _uiDocument = null;
        _sessionUiDocument = null;
        Engine.Log("shutdown");
    }
}


public sealed class TestComponent : Component
{
    public override void OnStart()
    {
        if (Transform.Position != new Vec3(4, 5, 6))
            throw new InvalidOperationException("OnStart could not access its owner's transform.");
        Engine.Log("component start");
    }

    public override void OnFixedUpdate(float fixedDt)
    {
        if (fixedDt != 1f / 60)
            throw new InvalidOperationException("Incorrect component fixed timestep.");
        Engine.Log("component fixed");
    }

    public override void OnUpdate(float dt) => Engine.Log("component update");
    public override void OnLateUpdate(float dt) => Engine.Log("component late");
    public override void OnDestroy() => Engine.Log("component destroy");
}
