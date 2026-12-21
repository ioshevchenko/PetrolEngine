using Petrol;

if (args.Length < 3)
{
    Console.Error.WriteLine("Usage: Petrol.SandboxTests <TestMode.dll> <DebugOverlay.dll> <SandboxViolations.dll>");
    return 2;
}

int failures = 0;

void ExpectAllowed(string label, string path)
{
    var result = AssemblyValidator.Validate(File.ReadAllBytes(path));
    if (!result.IsAllowed)
    {
        Console.Error.WriteLine($"[FAIL] Expected {label} to be allowed, but got violations:");
        foreach (var v in result.Violations)
            Console.Error.WriteLine($"  - {v}");
        failures++;
    }
    else
    {
        Console.WriteLine($"[PASS] {label} allowed");
    }
}

ExpectAllowed("Petrol.TestMode", args[0]);
ExpectAllowed("Petrol.DebugOverlay", args[1]);

var badResult = AssemblyValidator.Validate(File.ReadAllBytes(args[2]));
if (badResult.IsAllowed)
{
    Console.Error.WriteLine("[FAIL] Expected Petrol.SandboxViolations to be rejected!");
    failures++;
}
else
{
    var joined = string.Join("\n", badResult.Violations);
    string[] expectedSubstrings =
    [
        "System.IO.File",
        "System.Diagnostics.Process",
        "P/Invoke",
        "System.Reflection.Assembly::Load",
        "System.Type::GetType",
        "Unsafe pointer",
    ];
    foreach (var needle in expectedSubstrings)
    {
        if (!joined.Contains(needle, StringComparison.Ordinal))
        {
            Console.Error.WriteLine($"[FAIL] Missing expected violation containing '{needle}'. Actual:\n{joined}");
            failures++;
        }
    }
    if (failures == 0)
    {
        Console.WriteLine($"[PASS] Petrol.SandboxViolations rejected with {badResult.Violations.Count} violations");
    }
}

return failures == 0 ? 0 : 1;
