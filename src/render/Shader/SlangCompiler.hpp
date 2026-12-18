#ifndef PETROLENGINE_SLANGCOMPILER_HPP
#define PETROLENGINE_SLANGCOMPILER_HPP

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <slang.h>
#include <slang-com-ptr.h>

#include "ShaderDesc.hpp"
#include "ShaderRoot.hpp"

namespace render::shader {

    struct CompiledShader {
        std::vector<uint8_t> bytecode;
        bool success = false;
        std::string errorLog;
    };

    class SlangCompiler {
    public:
        explicit SlangCompiler(std::vector<ShaderRoot> roots);
        ~SlangCompiler();

        SlangCompiler(const SlangCompiler&) = delete;
        SlangCompiler& operator=(const SlangCompiler&) = delete;

        // Compile with type specialization (Slang generics). `rootId` selects the owning
        // shader root; its directory is searched before the core root and other roots.
        CompiledShader compile(
            const std::string& rootId,
            const std::string& modulePath,
            const std::string& entryPoint,
            SlangStage stage,
            const std::vector<TypeSpecialization>& specializations,
            const std::vector<std::string>& defines = {},
            SlangCompileTarget target = SLANG_DXBC
        );

        // Compile to HLSL string (fallback)
        CompiledShader compileToHLSL(
            const std::string& rootId,
            const std::string& modulePath,
            const std::string& entryPoint,
            SlangStage stage,
            const std::vector<TypeSpecialization>& specializations,
            const std::vector<std::string>& defines = {}
        );

        [[nodiscard]] const ShaderRoot* findRoot(const std::string& rootId) const;

    private:
        Slang::ComPtr<slang::IGlobalSession> m_globalSession;
        std::vector<ShaderRoot> m_roots;
        std::string m_coreRoot;

        // One persistent ISession per (rootId + target + sorted defines) combination.
        // Slang caches parsed modules inside a session, so reusing it across compile()
        // calls avoids re-parsing shared imports for every entry point / material.
        std::unordered_map<std::string, Slang::ComPtr<slang::ISession>> m_sessions;

        slang::ISession* sessionFor(const std::string& rootId,
                                    SlangCompileTarget target,
                                    const std::vector<std::string>& defines);

        CompiledShader compileInternal(
            const std::string& rootId,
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
