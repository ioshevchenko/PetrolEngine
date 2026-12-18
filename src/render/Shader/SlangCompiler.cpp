#include "SlangCompiler.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace render::shader {

    SlangCompiler::SlangCompiler(const std::string& shaderDir)
        : m_shaderDir(shaderDir) {
        slang::createGlobalSession(m_globalSession.writeRef());
        if (!m_globalSession)
            std::printf("[SlangCompiler] Failed to create Slang global session\n");
    }

    SlangCompiler::~SlangCompiler() = default;

    CompiledShader SlangCompiler::compile(
        const std::string& modulePath,
        const std::string& entryPoint,
        SlangStage stage,
        const std::vector<TypeSpecialization>& specializations,
        const std::vector<std::string>& defines,
        SlangCompileTarget target)
    {
        return compileInternal(modulePath, entryPoint, stage, specializations, defines, target);
    }

    CompiledShader SlangCompiler::compileToHLSL(
        const std::string& modulePath,
        const std::string& entryPoint,
        SlangStage stage,
        const std::vector<TypeSpecialization>& specializations,
        const std::vector<std::string>& defines)
    {
        return compileInternal(modulePath, entryPoint, stage, specializations, defines, SLANG_HLSL);
    }

    slang::ISession* SlangCompiler::sessionFor(
        SlangCompileTarget target, const std::vector<std::string>& defines)
    {
        // Key the persistent session by target + sorted defines so different define-sets
        // don't collide. In practice defines is empty and there is a single DXBC session.
        std::string key = std::to_string(static_cast<int>(target));
        std::vector<std::string> sorted(defines);
        std::sort(sorted.begin(), sorted.end());
        for (auto& d : sorted) { key += '\0'; key += d; }

        auto it = m_sessions.find(key);
        if (it != m_sessions.end())
            return it->second;

        slang::TargetDesc targetDesc = {};
        targetDesc.format = target;
        if (target == SLANG_DXBC || target == SLANG_DXIL)
            targetDesc.profile = m_globalSession->findProfile("sm_5_0");

        const char* searchPaths[] = { m_shaderDir.c_str() };

        std::vector<slang::PreprocessorMacroDesc> macros;
        for (auto& def : sorted) {
            slang::PreprocessorMacroDesc macro;
            macro.name = def.c_str();
            macro.value = "1";
            macros.push_back(macro);
        }

        slang::CompilerOptionEntry noMangleOption;
        noMangleOption.name = slang::CompilerOptionName::NoMangle;
        noMangleOption.value.kind = slang::CompilerOptionValueKind::Int;
        noMangleOption.value.intValue0 = 1;

        slang::SessionDesc sessionDesc = {};
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;
        sessionDesc.searchPaths = searchPaths;
        sessionDesc.searchPathCount = 1;
        sessionDesc.preprocessorMacros = macros.data();
        sessionDesc.preprocessorMacroCount = static_cast<SlangInt>(macros.size());
        sessionDesc.compilerOptionEntries = &noMangleOption;
        sessionDesc.compilerOptionEntryCount = 1;

        Slang::ComPtr<slang::ISession> session;
        m_globalSession->createSession(sessionDesc, session.writeRef());
        if (!session)
            return nullptr;

        return m_sessions.emplace(std::move(key), session).first->second;
    }

    CompiledShader SlangCompiler::compileInternal(
        const std::string& modulePath,
        const std::string& entryPoint,
        SlangStage stage,
        const std::vector<TypeSpecialization>& specializations,
        const std::vector<std::string>& defines,
        SlangCompileTarget target)
    {
        CompiledShader result;

        if (!m_globalSession) {
            result.errorLog = "No Slang global session";
            return result;
        }

        slang::ISession* session = sessionFor(target, defines);
        if (!session) {
            result.errorLog = "Failed to create Slang session";
            return result;
        }

        // Load the main module
        Slang::ComPtr<slang::IBlob> diagnosticsBlob;
        slang::IModule* module = session->loadModule(
            modulePath.c_str(), diagnosticsBlob.writeRef());

        if (diagnosticsBlob) {
            result.errorLog = static_cast<const char*>(diagnosticsBlob->getBufferPointer());
        }
        if (!module) {
            std::printf("[SlangCompiler] Failed to load module '%s': %s\n",
                        modulePath.c_str(), result.errorLog.c_str());
            return result;
        }

        // Find entry point
        Slang::ComPtr<slang::IEntryPoint> entryPointComp;
        module->findEntryPointByName(entryPoint.c_str(), entryPointComp.writeRef());
        if (!entryPointComp) {
            result.errorLog = "Entry point '" + entryPoint + "' not found in module";
            return result;
        }

        // Compose program from module + entry point
        slang::IComponentType* components[] = { module, entryPointComp };
        Slang::ComPtr<slang::IComponentType> composedProgram;
        session->createCompositeComponentType(
            components, 2, composedProgram.writeRef(), diagnosticsBlob.writeRef());

        if (!composedProgram) {
            if (diagnosticsBlob)
                result.errorLog = static_cast<const char*>(diagnosticsBlob->getBufferPointer());
            return result;
        }

        // Apply type specializations if any
        Slang::ComPtr<slang::IComponentType> specializedProgram;
        if (!specializations.empty()) {
            std::vector<slang::SpecializationArg> args;
            auto* layout = composedProgram->getLayout();

            for (auto& spec : specializations) {
                slang::SpecializationArg arg;
                arg.kind = slang::SpecializationArg::Kind::Type;
                arg.type = layout->findTypeByName(spec.concreteType.c_str());
                if (!arg.type) {
                    result.errorLog = "Type '" + spec.concreteType + "' not found";
                    return result;
                }
                args.push_back(arg);
            }

            composedProgram->specialize(
                args.data(), static_cast<SlangInt>(args.size()),
                specializedProgram.writeRef(), diagnosticsBlob.writeRef());

            if (!specializedProgram) {
                if (diagnosticsBlob)
                    result.errorLog = static_cast<const char*>(diagnosticsBlob->getBufferPointer());
                return result;
            }
        } else {
            specializedProgram = composedProgram;
        }

        // Link
        Slang::ComPtr<slang::IComponentType> linkedProgram;
        specializedProgram->link(linkedProgram.writeRef(), diagnosticsBlob.writeRef());
        if (!linkedProgram) {
            if (diagnosticsBlob)
                result.errorLog = static_cast<const char*>(diagnosticsBlob->getBufferPointer());
            return result;
        }

        // Get compiled code
        Slang::ComPtr<slang::IBlob> codeBlob;
        linkedProgram->getEntryPointCode(0, 0, codeBlob.writeRef(), diagnosticsBlob.writeRef());

        if (diagnosticsBlob && diagnosticsBlob->getBufferSize() > 0) {
            result.errorLog = static_cast<const char*>(diagnosticsBlob->getBufferPointer());
        }

        if (!codeBlob || codeBlob->getBufferSize() == 0) {
            std::printf("[SlangCompiler] Code generation failed: %s\n", result.errorLog.c_str());
            return result;
        }

        result.bytecode.resize(codeBlob->getBufferSize());
        std::memcpy(result.bytecode.data(), codeBlob->getBufferPointer(), codeBlob->getBufferSize());
        result.success = true;

        return result;
    }

}
