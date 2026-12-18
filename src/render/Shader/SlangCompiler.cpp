#include "SlangCompiler.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace render::shader {

    SlangCompiler::SlangCompiler(std::vector<ShaderRoot> roots)
        : m_roots(std::move(roots)) {
        slang::createGlobalSession(m_globalSession.writeRef());
        if (!m_globalSession)
            std::printf("[SlangCompiler] Failed to create Slang global session\n");
        for (const auto& root : m_roots) {
            if (root.id == "core") {
                m_coreRoot = root.directory.string();
                break;
            }
        }
    }

    SlangCompiler::~SlangCompiler() = default;

    const ShaderRoot* SlangCompiler::findRoot(const std::string& rootId) const {
        for (const auto& root : m_roots) {
            if (root.id == rootId) return &root;
        }
        return nullptr;
    }

    CompiledShader SlangCompiler::compile(
        const std::string& rootId,
        const std::string& modulePath,
        const std::string& entryPoint,
        SlangStage stage,
        const std::vector<TypeSpecialization>& specializations,
        const std::vector<std::string>& defines,
        SlangCompileTarget target)
    {
        return compileInternal(rootId, modulePath, entryPoint, stage, specializations, defines, target);
    }

    CompiledShader SlangCompiler::compileToHLSL(
        const std::string& rootId,
        const std::string& modulePath,
        const std::string& entryPoint,
        SlangStage stage,
        const std::vector<TypeSpecialization>& specializations,
        const std::vector<std::string>& defines)
    {
        return compileInternal(rootId, modulePath, entryPoint, stage, specializations, defines, SLANG_HLSL);
    }

    slang::ISession* SlangCompiler::sessionFor(
        const std::string& rootId, SlangCompileTarget target,
        const std::vector<std::string>& defines)
    {
        std::string key = rootId;
        key += '\0';
        key += std::to_string(static_cast<int>(target));
        std::vector<std::string> sorted(defines);
        std::sort(sorted.begin(), sorted.end());
        for (const auto& d : sorted) { key += '\0'; key += d; }

        auto it = m_sessions.find(key);
        if (it != m_sessions.end())
            return it->second;

        const ShaderRoot* ownRoot = findRoot(rootId);
        if (!ownRoot) return nullptr;

        // Core root is searched first so a module can never shadow an engine/* module.
        std::vector<std::string> searchPathStorage;
        if (!m_coreRoot.empty()) searchPathStorage.push_back(m_coreRoot);
        if (std::find(searchPathStorage.begin(), searchPathStorage.end(),
                      ownRoot->directory.string()) == searchPathStorage.end()) {
            searchPathStorage.push_back(ownRoot->directory.string());
        }
        for (const auto& root : m_roots) {
            if (root.id == rootId || root.id == "core") continue;
            if (!m_coreRoot.empty() && root.directory.string() == m_coreRoot) continue;
            if (std::find(searchPathStorage.begin(), searchPathStorage.end(),
                          root.directory.string()) == searchPathStorage.end()) {
                searchPathStorage.push_back(root.directory.string());
            }
        }
        std::vector<const char*> searchPaths;
        searchPaths.reserve(searchPathStorage.size());
        for (const auto& path : searchPathStorage) searchPaths.push_back(path.c_str());

        slang::TargetDesc targetDesc = {};
        targetDesc.format = target;
        if (target == SLANG_DXBC || target == SLANG_DXIL)
            targetDesc.profile = m_globalSession->findProfile("sm_5_0");

        std::vector<std::string> macroNames;
        std::vector<std::string> macroValues;
        macroNames.reserve(sorted.size());
        macroValues.reserve(sorted.size());
        for (const auto& def : sorted) {
            const size_t eq = def.find('=');
            if (eq == std::string::npos) {
                macroNames.push_back(def);
                macroValues.emplace_back("1");
            } else {
                macroNames.push_back(def.substr(0, eq));
                macroValues.push_back(eq + 1 < def.size() ? def.substr(eq + 1) : std::string("1"));
            }
        }
        std::vector<slang::PreprocessorMacroDesc> macros;
        macros.reserve(sorted.size());
        for (size_t i = 0; i < macroNames.size(); ++i) {
            slang::PreprocessorMacroDesc macro;
            macro.name = macroNames[i].c_str();
            macro.value = macroValues[i].c_str();
            macros.push_back(macro);
        }

        slang::CompilerOptionEntry noMangleOption;
        noMangleOption.name = slang::CompilerOptionName::NoMangle;
        noMangleOption.value.kind = slang::CompilerOptionValueKind::Int;
        noMangleOption.value.intValue0 = 1;

        slang::SessionDesc sessionDesc = {};
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;
        sessionDesc.searchPaths = searchPaths.data();
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPaths.size());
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
        const std::string& rootId,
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
        if (!findRoot(rootId)) {
            result.errorLog = "Unknown shader root '" + rootId + "'";
            return result;
        }

        slang::ISession* session = sessionFor(rootId, target, defines);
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
            std::printf("[SlangCompiler] Failed to load module '%s' from root '%s': %s\n",
                        modulePath.c_str(), rootId.c_str(), result.errorLog.c_str());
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
