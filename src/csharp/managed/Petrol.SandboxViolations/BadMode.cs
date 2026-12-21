using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using Petrol;

// Deliberately malicious test fixture: exercises every Level-2 sandbox rejection rule.
public sealed class BadMode : GameMode
{
    private unsafe int* _badPtr;

    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentProcessId();

    public override void OnStart()
    {
        _ = File.ReadAllText("secret.txt");
        _ = Process.Start("calc");
        _ = GetCurrentProcessId();
        _ = Assembly.Load("System.Net.Http");
        _ = Type.GetType("System.IO.File");
        unsafe
        {
            int x = 1;
            _badPtr = &x;
            *_badPtr = 2;
        }
    }
}
