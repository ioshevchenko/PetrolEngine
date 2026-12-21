using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.Metadata.Ecma335;
using System.Reflection.PortableExecutable;

namespace Petrol;

public sealed record AssemblyValidationResult(bool IsAllowed, IReadOnlyList<string> Violations)
{
    public static AssemblyValidationResult Ok { get; } = new(true, Array.Empty<string>());
}

/// <summary>
/// Level-2 soft-sandbox static IL &amp; metadata validator for untrusted C# mode assemblies.
/// Inspects the exact byte buffer before it is passed to AssemblyLoadContext.LoadFromStream
/// (preventing TOCTOU file swaps) using System.Reflection.Metadata with zero external packages.
/// </summary>
public static class AssemblyValidator
{
    private static readonly HashSet<string> AllowedNamespaces = new(StringComparer.Ordinal)
    {
        "Petrol",
        "System.Buffers",
        "System.Collections",
        "System.Collections.Generic",
        "System.Collections.Immutable",
        "System.Collections.ObjectModel",
        "System.Diagnostics.CodeAnalysis",
        "System.Globalization",
        "System.Linq",
        "System.Numerics",
        "System.Text",
        "System.Text.RegularExpressions",
        "System.Threading.Tasks",
    };

    // Internal engine host types inside the Petrol namespace that modes must never reference.
    private static readonly HashSet<string> BlockedPetrolTypes = new(StringComparer.Ordinal)
    {
        "ModeHost",
        "MountHost",
        "MountNative",
        "Native",
        "AssemblyValidator",
        "AssemblyValidationResult",
    };

    // Safe subset of the root `System` namespace.
    private static readonly HashSet<string> AllowedSystemTypes = new(StringComparer.Ordinal)
    {
        "Object", "ValueType", "Enum", "Void", "String", "Char", "Boolean",
        "Byte", "SByte", "Int16", "UInt16", "Int32", "UInt32", "Int64", "UInt64",
        "Single", "Double", "Decimal", "Half",
        "Array", "Span`1", "ReadOnlySpan`1", "Memory`1", "ReadOnlyMemory`1", "MemoryExtensions",
        "Range", "Index", "Nullable`1",
        "Tuple", "Tuple`1", "Tuple`2", "Tuple`3", "Tuple`4", "Tuple`5", "Tuple`6", "Tuple`7", "Tuple`8",
        "ValueTuple", "ValueTuple`1", "ValueTuple`2", "ValueTuple`3", "ValueTuple`4", "ValueTuple`5", "ValueTuple`6", "ValueTuple`7", "ValueTuple`8",
        "Action", "Action`1", "Action`2", "Action`3", "Action`4", "Action`5", "Action`6", "Action`7", "Action`8",
        "Func`1", "Func`2", "Func`3", "Func`4", "Func`5", "Func`6", "Func`7", "Func`8", "Func`9",
        "Predicate`1", "Comparison`1", "Converter`2", "EventHandler", "EventHandler`1", "EventArgs",
        // Field-like C# events lower to Delegate.Combine/Remove + Interlocked.CompareExchange.
        "Delegate", "MulticastDelegate",
        "IDisposable", "IAsyncDisposable", "IEquatable`1", "IComparable", "IComparable`1",
        "IFormattable", "ISpanFormattable", "IFormatProvider", "ICloneable", "IReadOnlyCollection`1",
        "Math", "MathF", "BitConverter", "Random", "Guid", "HashCode", "Convert",
        "DateTime", "DateTimeOffset", "TimeSpan", "DateOnly", "TimeOnly",
        "StringComparison", "StringComparer", "StringSplitOptions", "MidpointRounding", "TypeCode",
        "Attribute", "AttributeUsageAttribute", "AttributeTargets", "FlagsAttribute", "ObsoleteAttribute",
        "ParamArrayAttribute", "CLSCompliantAttribute", "NonSerializedAttribute", "SerializableAttribute",
        "Exception", "SystemException", "InvalidOperationException", "ArgumentException",
        "ArgumentNullException", "ArgumentOutOfRangeException", "NotSupportedException",
        "NotImplementedException", "IndexOutOfRangeException", "KeyNotFoundException",
        "FormatException", "OverflowException", "DivideByZeroException", "NullReferenceException",
        "RankException", "ObjectDisposedException", "TimeoutException", "AggregateException",
        "RuntimeTypeHandle", "RuntimeFieldHandle", "RuntimeMethodHandle", "Type", "WeakReference`1",
        "Environment",
    };

    // Pure in-memory stream types and path/directory helpers in System.IO. File contents and
    // process/network APIs stay blocked for sandboxed modes.
    private static readonly HashSet<string> AllowedSystemIoTypes = new(StringComparer.Ordinal)
    {
        "Stream", "MemoryStream", "BufferedStream",
        "BinaryReader", "BinaryWriter",
        "TextReader", "TextWriter", "StreamReader", "StreamWriter", "StringReader", "StringWriter",
        "SeekOrigin", "IOException", "EndOfStreamException", "InvalidDataException",
        "Path", "Directory",
    };

    // Compiler-generated infrastructure types in System.Runtime.CompilerServices (blocks Unsafe/Marshal/etc.).
    private static readonly HashSet<string> AllowedCompilerServicesTypes = new(StringComparer.Ordinal)
    {
        "CompilerGeneratedAttribute", "RuntimeCompatibilityAttribute", "CompilationRelaxationsAttribute",
        "NullableAttribute", "NullableContextAttribute", "IsReadOnlyAttribute", "IsByRefLikeAttribute",
        "ExtensionAttribute", "IteratorStateMachineAttribute", "AsyncStateMachineAttribute",
        "AsyncTaskMethodBuilder", "AsyncTaskMethodBuilder`1", "AsyncValueTaskMethodBuilder", "AsyncValueTaskMethodBuilder`1",
        "TaskAwaiter", "TaskAwaiter`1", "ConfiguredTaskAwaitable", "ConfiguredTaskAwaitable`1",
        "DefaultInterpolatedStringHandler", "InterpolatedStringHandlerAttribute", "InterpolatedStringHandlerArgumentAttribute",
        "RefSafetyRulesAttribute", "RequiredMemberAttribute", "CompilerFeatureRequiredAttribute",
        "ScopedRefAttribute", "InlineArrayAttribute", "CollectionBuilderAttribute", "ParamCollectionAttribute",
        "CallerMemberNameAttribute", "CallerFilePathAttribute", "CallerLineNumberAttribute", "CallerArgumentExpressionAttribute",
        "TupleElementNamesAttribute", "DecimalConstantAttribute", "SuppressIldasmAttribute",
        "RuntimeHelpers", "IsExternalInit", "NullablePublicOnlyAttribute", "DisablePrivateReflectionAttribute",
        "FixedBufferAttribute", "InternalsVisibleToAttribute", "AsyncMethodBuilderAttribute",
        "SwitchExpressionException", "IAsyncStateMachine", "ITuple",
    };

    private static readonly HashSet<string> AllowedDiagnosticsTypes = new(StringComparer.Ordinal)
    {
        "DebuggableAttribute", "DebuggingModes", "DebuggerBrowsableAttribute", "DebuggerBrowsableState",
        "DebuggerDisplayAttribute", "DebuggerHiddenAttribute", "DebuggerNonUserCodeAttribute",
        "DebuggerStepThroughAttribute", "DebuggerTypeProxyAttribute", "Stopwatch",
    };

    private static readonly HashSet<string> AllowedReflectionTypes = new(StringComparer.Ordinal)
    {
        "Assembly", "AssemblyCompanyAttribute", "AssemblyConfigurationAttribute", "AssemblyCopyrightAttribute",
        "AssemblyDescriptionAttribute", "AssemblyFileVersionAttribute", "AssemblyInformationalVersionAttribute",
        "AssemblyMetadataAttribute", "AssemblyProductAttribute", "AssemblyTitleAttribute",
        "AssemblyTrademarkAttribute", "AssemblyVersionAttribute", "DefaultMemberAttribute",
    };

    private static readonly HashSet<string> AllowedVersioningTypes = new(StringComparer.Ordinal)
    {
        "TargetFrameworkAttribute",
    };

    private static readonly HashSet<string> AllowedTypeMembers = new(StringComparer.Ordinal)
    {
        "GetTypeFromHandle", "get_Assembly", "get_Name", "get_FullName", "get_Namespace",
        "Equals", "op_Equality", "op_Inequality", "ToString",
    };

    private static readonly HashSet<string> AllowedAssemblyMembers = new(StringComparer.Ordinal)
    {
        "GetManifestResourceNames", "GetManifestResourceStream", "GetName",
    };

    private static readonly HashSet<string> AllowedUnsafeMembers = new(StringComparer.Ordinal)
    {
        // Roslyn C# 13+ emits Unsafe.As/AsRef/Add + MemoryMarshal.CreateReadOnlySpan when lowering
        // `params ReadOnlySpan<T>` (e.g. string.Format) onto BCL InlineArrayN<T>.
        "As",
        "AsRef",
        "Add",
    };

    private static readonly HashSet<string> AllowedMemoryMarshalMembers = new(StringComparer.Ordinal)
    {
        "CreateReadOnlySpan",
    };

    private static readonly HashSet<string> BlockedRuntimeHelpersMembers = new(StringComparer.Ordinal)
    {
        "GetUninitializedObject", "PrepareMethod", "PrepareDelegate", "PrepareContractedDelegate",
        "RunClassConstructor", "RunModuleConstructor", "AllocateTypeAssociatedMemory",
    };

    private static readonly HashSet<string> BlockedAssemblyRefs = new(StringComparer.OrdinalIgnoreCase)
    {
        "System.Diagnostics.Process",
        "System.IO.FileSystem",
        "System.IO.FileSystem.DriveInfo",
        "System.IO.FileSystem.Watcher",
        "System.Linq.Expressions",
        "System.Net.Http",
        "System.Net.Primitives",
        "System.Net.Requests",
        "System.Net.Sockets",
        "System.Net.WebClient",
        "System.Reflection.Emit",
        "System.Reflection.Emit.ILGeneration",
        "System.Reflection.Emit.Lightweight",
        "System.Runtime.Loader",
        "System.Security.Permissions",
        "Microsoft.Win32.Registry",
    };

    private static readonly HashSet<string> BlockedAttributeNames = new(StringComparer.Ordinal)
    {
        "DllImportAttribute",
        "LibraryImportAttribute",
        "UnmanagedCallersOnlyAttribute",
        "SuppressUnmanagedCodeSecurityAttribute",
        "SkipLocalsInitAttribute",
    };

    public static AssemblyValidationResult Validate(byte[] assemblyBytes)
    {
        ArgumentNullException.ThrowIfNull(assemblyBytes);
        var violations = new List<string>();

        using var stream = new MemoryStream(assemblyBytes, writable: false);
        using var peReader = new PEReader(stream);

        if (!peReader.HasMetadata)
        {
            violations.Add("Assembly has no CLI metadata.");
            return new AssemblyValidationResult(false, violations);
        }

        var corHeader = peReader.PEHeaders.CorHeader;
        if (corHeader is null || (corHeader.Flags & CorFlags.ILOnly) == 0)
        {
            violations.Add("Mixed-mode / native PE assemblies are not permitted in the sandbox.");
            return new AssemblyValidationResult(false, violations);
        }

        var reader = peReader.GetMetadataReader();

        CheckAssemblyReferences(reader, violations);
        CheckTypeReferences(reader, violations);
        CheckMemberReferences(reader, violations);
        CheckCustomAttributes(reader, violations);
        CheckFieldSignatures(reader, violations);
        CheckStandaloneSignatures(reader, violations);
        CheckMethodsAndIL(peReader, reader, violations);

        return violations.Count == 0
            ? AssemblyValidationResult.Ok
            : new AssemblyValidationResult(false, violations);
    }

    private static void CheckAssemblyReferences(MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.AssemblyReferences)
        {
            var asmRef = reader.GetAssemblyReference(handle);
            var name = reader.GetString(asmRef.Name);
            if (BlockedAssemblyRefs.Contains(name))
            {
                violations.Add($"Blocked assembly reference: '{name}'.");
            }
        }
    }

    private static void CheckTypeReferences(MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.TypeReferences)
        {
            var typeRef = reader.GetTypeReference(handle);
            // Nested TypeRefs inherit their enclosing TypeRef's namespace; validate top-level scope.
            if (typeRef.ResolutionScope.Kind == HandleKind.TypeReference)
                continue;

            var ns = reader.GetString(typeRef.Namespace);
            var name = reader.GetString(typeRef.Name);
            if (!IsTypeAllowed(ns, name))
            {
                violations.Add($"Blocked type reference: '{FormatType(ns, name)}'.");
            }
        }
    }

    private static void CheckMemberReferences(MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.MemberReferences)
        {
            var memberRef = reader.GetMemberReference(handle);
            var memberName = reader.GetString(memberRef.Name);
            if (memberRef.Parent.Kind != HandleKind.TypeReference)
                continue;

            var parent = reader.GetTypeReference((TypeReferenceHandle)memberRef.Parent);
            var ns = reader.GetString(parent.Namespace);
            var typeName = reader.GetString(parent.Name);

            if (ns == "System" && typeName == "Type" && !AllowedTypeMembers.Contains(memberName))
            {
                violations.Add($"Blocked System.Type member: 'System.Type::{memberName}'.");
            }
            else if (ns == "System.Reflection" && typeName == "Assembly" && !AllowedAssemblyMembers.Contains(memberName))
            {
                violations.Add($"Blocked System.Reflection.Assembly member: 'System.Reflection.Assembly::{memberName}'.");
            }
            else if (ns == "System.Runtime.CompilerServices" && typeName == "RuntimeHelpers" &&
                     BlockedRuntimeHelpersMembers.Contains(memberName))
            {
                violations.Add($"Blocked RuntimeHelpers member: 'RuntimeHelpers::{memberName}'.");
            }
            else if (ns == "System.Runtime.CompilerServices" && typeName == "Unsafe" &&
                     !AllowedUnsafeMembers.Contains(memberName))
            {
                violations.Add($"Blocked Unsafe member: 'Unsafe::{memberName}'.");
            }
            else if (ns == "System.Runtime.InteropServices" && typeName == "MemoryMarshal" &&
                     !AllowedMemoryMarshalMembers.Contains(memberName))
            {
                violations.Add($"Blocked MemoryMarshal member: 'MemoryMarshal::{memberName}'.");
            }
        }
    }

    private static void CheckCustomAttributes(MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.CustomAttributes)
        {
            var attr = reader.GetCustomAttribute(handle);
            if (attr.Constructor.Kind != HandleKind.MemberReference)
                continue;
            var ctor = reader.GetMemberReference((MemberReferenceHandle)attr.Constructor);
            if (ctor.Parent.Kind != HandleKind.TypeReference)
                continue;
            var attrType = reader.GetTypeReference((TypeReferenceHandle)ctor.Parent);
            var attrName = reader.GetString(attrType.Name);
            if (BlockedAttributeNames.Contains(attrName))
            {
                violations.Add($"Blocked custom attribute: '{FormatType(reader.GetString(attrType.Namespace), attrName)}'.");
            }
        }
    }

    private static void CheckFieldSignatures(MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.FieldDefinitions)
        {
            var field = reader.GetFieldDefinition(handle);
            var sig = reader.GetBlobReader(field.Signature);
            if (SignatureContainsUnmanagedPointer(sig))
            {
                violations.Add($"Unsafe pointer type in field '{reader.GetString(field.Name)}'.");
            }
        }
    }

    private static void CheckStandaloneSignatures(MetadataReader reader, List<string> violations)
    {
        int count = reader.GetTableRowCount(TableIndex.StandAloneSig);
        for (int row = 1; row <= count; ++row)
        {
            var standalone = reader.GetStandaloneSignature(MetadataTokens.StandaloneSignatureHandle(row));
            var sig = reader.GetBlobReader(standalone.Signature);
            if (SignatureContainsUnmanagedPointer(sig))
            {
                violations.Add("Unsafe pointer type in local variable or calli signature.");
            }
        }
    }

    private static void CheckMethodsAndIL(PEReader peReader, MetadataReader reader, List<string> violations)
    {
        foreach (var handle in reader.MethodDefinitions)
        {
            var method = reader.GetMethodDefinition(handle);
            var methodName = reader.GetString(method.Name);

            if ((method.Attributes & MethodAttributes.PinvokeImpl) != 0)
            {
                violations.Add($"P/Invoke method is not allowed: '{methodName}'.");
            }
            if ((method.ImplAttributes & (MethodImplAttributes.InternalCall | MethodImplAttributes.Unmanaged)) != 0)
            {
                violations.Add($"Unmanaged/InternalCall method is not allowed: '{methodName}'.");
            }

            var sig = reader.GetBlobReader(method.Signature);
            if (SignatureContainsUnmanagedPointer(sig))
            {
                violations.Add($"Unsafe pointer type in method signature: '{methodName}'.");
            }

            if (method.RelativeVirtualAddress == 0)
                continue;

            var body = peReader.GetMethodBody(method.RelativeVirtualAddress);
            ScanIL(body.GetILBytes(), methodName, violations);
        }
    }

    // Walks ECMA-335 IL bytecode and rejects unsafe instructions (calli, jmp, localloc, cpblk, initblk, arglist).
    private static void ScanIL(byte[]? il, string methodName, List<string> violations)
    {
        if (il is null || il.Length == 0)
            return;

        int i = 0;
        while (i < il.Length)
        {
            byte op = il[i++];
            if (op == 0xFE)
            {
                if (i >= il.Length)
                {
                    violations.Add($"Truncated two-byte IL opcode in '{methodName}'.");
                    return;
                }
                byte op2 = il[i++];
                switch (op2)
                {
                    case 0x00: violations.Add($"Unsafe IL opcode 'arglist' in '{methodName}'."); break;
                    case 0x0F: violations.Add($"Unsafe IL opcode 'localloc' in '{methodName}'."); break;
                    case 0x17: violations.Add($"Unsafe IL opcode 'cpblk' in '{methodName}'."); break;
                    case 0x18: violations.Add($"Unsafe IL opcode 'initblk' in '{methodName}'."); break;
                }
                i += TwoByteOperandSize(op2);
            }
            else
            {
                switch (op)
                {
                    case 0x27: violations.Add($"Unsafe IL opcode 'jmp' in '{methodName}'."); break;
                    case 0x29: violations.Add($"Unsafe IL opcode 'calli' in '{methodName}'."); break;
                }

                if (op == 0x45) // switch: uint32 count followed by count * int32 offsets
                {
                    if (i + 4 > il.Length)
                    {
                        violations.Add($"Truncated switch instruction in '{methodName}'.");
                        return;
                    }
                    uint count = BitConverter.ToUInt32(il, i);
                    i += 4;
                    long skip = (long)count * 4;
                    if (skip < 0 || i + skip > il.Length)
                    {
                        violations.Add($"Invalid switch table in '{methodName}'.");
                        return;
                    }
                    i += (int)skip;
                }
                else
                {
                    i += OneByteOperandSize(op);
                }
            }
        }
    }

    private static int OneByteOperandSize(byte op) => op switch
    {
        // Short branch / short var / int8
        0x0E or 0x0F or 0x10 or 0x11 or 0x12 or 0x13 or 0x1F => 1,
        >= 0x2B and <= 0x37 => 1,
        0xDE => 1, // leave.s
        // int32 / float32 / token / branch
        0x20 or 0x22 or 0x27 or 0x28 or 0x29 => 4,
        >= 0x38 and <= 0x44 => 4,
        0x6F or 0x70 or 0x71 or 0x72 or 0x73 or 0x74 or 0x75 or 0x79 => 4,
        0x7B or 0x7C or 0x7D or 0x7E or 0x7F or 0x80 or 0x81 => 4,
        0x8C or 0x8D or 0x8F or 0xA3 or 0xA4 or 0xA5 or 0xC2 or 0xC6 or 0xD0 or 0xDD => 4,
        // int64 / float64
        0x21 or 0x23 => 8,
        _ => 0,
    };

    private static int TwoByteOperandSize(byte op2) => op2 switch
    {
        0x09 or 0x0A or 0x0B or 0x0C or 0x0D or 0x0E => 2, // ldarg/starg/ldloc/stloc
        0x12 => 1,                                         // unaligned.
        0x06 or 0x07 or 0x15 or 0x16 or 0x1C => 4,         // ldftn, ldvirtftn, initobj, constrained., sizeof
        _ => 0,
    };

    // Scans a raw ECMA-335 signature blob for ELEMENT_TYPE_PTR (0x0F) or ELEMENT_TYPE_FNPTR (0x1B).
    private static bool SignatureContainsUnmanagedPointer(BlobReader reader)
    {
        if (reader.Length == 0)
            return false;
        byte header = reader.ReadByte();
        byte kind = (byte)(header & 0x0F);
        switch (kind)
        {
            case 0x06: // FIELD
                return TypeSigHasPointer(ref reader);
            case 0x07: // LOCAL_SIG
            {
                int count = reader.ReadCompressedInteger();
                for (int i = 0; i < count; ++i)
                {
                    if (TypeSigHasPointer(ref reader))
                        return true;
                }
                return false;
            }
            default: // METHOD / PROPERTY
            {
                if ((header & 0x10) != 0) // GENERIC
                    _ = reader.ReadCompressedInteger();
                int paramCount = reader.ReadCompressedInteger();
                if (TypeSigHasPointer(ref reader)) // return type
                    return true;
                for (int i = 0; i < paramCount && reader.RemainingBytes > 0; ++i)
                {
                    if (TypeSigHasPointer(ref reader))
                        return true;
                }
                return false;
            }
        }
    }

    private static bool TypeSigHasPointer(ref BlobReader reader)
    {
        while (reader.RemainingBytes > 0)
        {
            byte code = reader.ReadByte();
            switch (code)
            {
                case 0x0F: // ELEMENT_TYPE_PTR
                case 0x1B: // ELEMENT_TYPE_FNPTR
                    return true;
                case 0x10: // BYREF
                case 0x1D: // SZARRAY
                case 0x45: // PINNED
                    continue;
                case 0x1F: // CMOD_REQD
                case 0x20: // CMOD_OPT
                    _ = reader.ReadCompressedInteger();
                    continue;
                case 0x11: // VALUETYPE
                case 0x12: // CLASS
                    _ = reader.ReadCompressedInteger();
                    return false;
                case 0x13: // VAR
                case 0x1E: // MVAR
                    _ = reader.ReadCompressedInteger();
                    return false;
                case 0x14: // ARRAY
                {
                    if (TypeSigHasPointer(ref reader))
                        return true;
                    _ = reader.ReadCompressedInteger(); // rank
                    int numSizes = reader.ReadCompressedInteger();
                    for (int s = 0; s < numSizes; ++s) _ = reader.ReadCompressedInteger();
                    int numLoBounds = reader.ReadCompressedInteger();
                    for (int b = 0; b < numLoBounds; ++b) _ = reader.ReadCompressedSignedInteger();
                    return false;
                }
                case 0x15: // GENERICINST
                {
                    if (TypeSigHasPointer(ref reader))
                        return true;
                    int argCount = reader.ReadCompressedInteger();
                    for (int a = 0; a < argCount; ++a)
                    {
                        if (TypeSigHasPointer(ref reader))
                            return true;
                    }
                    return false;
                }
                case 0x41: // SENTINEL
                    continue;
                default:
                    return false;
            }
        }
        return false;
    }

    private static bool IsTypeAllowed(string ns, string name)
    {
        if (ns == "Petrol" || ns.StartsWith("Petrol.", StringComparison.Ordinal))
            return !BlockedPetrolTypes.Contains(name);

        if (AllowedNamespaces.Contains(ns))
            return true;

        return ns switch
        {
            "System" => AllowedSystemTypes.Contains(name),
            "System.IO" => AllowedSystemIoTypes.Contains(name),
            "System.Runtime.CompilerServices" =>
                AllowedCompilerServicesTypes.Contains(name) ||
                name.StartsWith("InlineArray", StringComparison.Ordinal) ||
                name == "Unsafe",
            "System.Runtime.InteropServices" =>
                name == "MemoryMarshal" || name == "CollectionsMarshal",
            "System.Diagnostics" => AllowedDiagnosticsTypes.Contains(name),
            "System.Reflection" => AllowedReflectionTypes.Contains(name),
            "System.Runtime.Versioning" => AllowedVersioningTypes.Contains(name),
            "System.Threading" => name == "Interlocked",
            _ => false,
        };
    }

    private static string FormatType(string ns, string name) =>
        string.IsNullOrEmpty(ns) ? name : $"{ns}.{name}";
}
