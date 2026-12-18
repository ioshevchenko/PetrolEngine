#ifndef PETROLENGINE_SLANGCOMPILER_HPP
#define PETROLENGINE_SLANGCOMPILER_HPP

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <slang.h>
#include <slang-com-ptr.h>

namespace render::shader {

    struct CompiledShader {
        std::vector<uint8_t> bytecode;
        bool success = false;
        std::string errorLog;
    };

    struct TypeSpecialization {
        std::string typeParamName;   // "TMaterial"
        std::string concreteType;    // "DiffuseNormalMaterial"
    };

    class SlangCompiler {
    public:
        SlangCompiler(const std::string& shaderDir);
        ~SlangCompiler();

        SlangCompiler(const SlangCompiler&) = delete;
        SlangCompiler& operator=(const SlangCompiler&) = delete;

        // Compile with type specialization (Slang generics)
        CompiledShader compile(
            const std::string& modulePath,
            const std::string& entryPoint,
            SlangStage stage,
            const std::vector<TypeSpecialization>& specializations,
            const std::vector<std::string>& defines = {},
            SlangCompileTarget target = SLANG_DXBC
        );

        // Compile to HLSL string (fallback)
        CompiledShader compileToHLSL(
            const std::string& modulePath,
            const std::string& entryPoint,
            SlangStage stage,
            const std::vector<TypeSpecialization>& specializations,
            const std::vector<std::string>& defines = {}
        );

    private:
        Slang::ComPtr<slang::IGlobalSession> m_globalSession;
        std::string m_shaderDir;

        // One persistent ISession per (target + defines) combination. Slang caches the
        // modules it parses inside a session, so reusing it across compile() calls avoids
        // re-parsing generic.slang (and its imports) for every entry point / material.
        std::unordered_map<std::string, Slang::ComPtr<slang::ISession>> m_sessions;

        slang::ISession* sessionFor(SlangCompileTarget target,
                                    const std::vector<std::string>& defines);

        CompiledShader compileInternal(
            const std::string& modulePath,
            const std::string& entryPoint,
            SlangStage stage,
            const std::vector<TypeSpecialization>& specializations,
            const std::vector<std::string>& defines,
            SlangCompileTarget target
        );
    };

}

#endif
