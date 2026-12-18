namespace Petrol;

public abstract class GameMode
{
    public virtual void OnStart() { }
    public virtual void OnFixedUpdate(float fixedDt) { }
    public virtual void OnUpdate(float dt) { }
    public virtual void OnLateUpdate(float dt) { }
    public virtual void OnSessionReset() { }
    public virtual void OnShutdown() { }
}
