// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/scratch.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/runtime/runtime.h>

#include <3rd_parties/slang/nwb_global_session.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CompiledTestShaderLibraryView;

class CompiledTestShaderLibrary final : NoCopy{
public:
    explicit CompiledTestShaderLibrary(const AStringView moduleName, const AStringView root = NWB_ECS_GRAPHICS_TEST_SHADER_ROOT, const AStringView directory = NWB_ECS_GRAPHICS_TEST_SHADER_DIR)
        : m_arena(Name("tests/unit/ecs_graphics/slang_compile"))
        , m_entryNamesById(0u, Hasher<Name>(), EqualTo<Name>(), m_arena)
    {
        const AString<Core::Alloc::ScratchArena> slangiDir(directory, m_arena);
        AString<Core::Alloc::ScratchArena> slangiGeneric(slangiDir, m_arena);
        slangiGeneric.append("/").append(moduleName).append(".adhd.slangi");
        const AString<Core::Alloc::ScratchArena> module(moduleName, m_arena);
        AString<Core::Alloc::ScratchArena> sourcePath(moduleName, m_arena);
        sourcePath.append(".slang");

        if(!Bindings::Slang::CreateGlobalSession(m_globalSession))
            return;

        static constexpr const char* s_CompilerArgs[] = {
            "-target", "spirv",
            "-emit-spirv-directly",
            "-fvk-use-entrypoint-name",
            "-warnings-as-errors", "all",
            "-matrix-layout-row-major",
            "-fvk-use-scalar-layout",
            "-profile", "spirv_1_5",
            "-capability", "SPV_KHR_non_semantic_info",
            "-capability", "SPV_GOOGLE_user_type",
            "-capability", "spvDerivativeControl",
            "-capability", "spvImageQuery",
            "-capability", "spvImageGatherExtended",
            "-capability", "spvSparseResidency",
            "-capability", "spvMinLod",
            "-capability", "spvFragmentFullyCoveredEXT",
            "-capability", "spvShaderNonUniformEXT",
            "-capability", "spvGroupNonUniform",
            "-capability", "spvGroupNonUniformBallot",
            "-capability", "spvGroupNonUniformVote",
            "-capability", "spvGroupNonUniformArithmetic",
            "-capability", "spvGroupNonUniformQuad",
            "-capability", "spvAtomicFloat32AddEXT",
            "-capability", "spvAtomicFloat32MinMaxEXT",
            "-capability", "spvInt64Atomics"
        };

        slang::SessionDesc sessionDesc{};
        sessionDesc.structureSize = sizeof(slang::SessionDesc);
        Slang::ComPtr<ISlangUnknown> auxAllocation;
        if(SLANG_FAILED(m_globalSession->parseCommandLineArguments(static_cast<int>(LengthOf(s_CompilerArgs)), s_CompilerArgs, &sessionDesc, auxAllocation.writeRef())))
            return;
        if(sessionDesc.defaultMatrixLayoutMode == SLANG_MATRIX_LAYOUT_MODE_UNKNOWN)
            sessionDesc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_ROW_MAJOR;
        const char* searchPaths[] = { slangiDir.c_str() };
        if(!slangiDir.empty() && sessionDesc.searchPathCount == 0){
            sessionDesc.searchPaths = searchPaths;
            sessionDesc.searchPathCount = 1;
        }

        if(SLANG_FAILED(m_globalSession->createSession(sessionDesc, m_session.writeRef())) || !m_session)
            return;

        AString<Core::Alloc::ScratchArena> wrapperSource(m_arena);
        wrapperSource.assign("#include \"");
        wrapperSource.append(slangiGeneric.data(), slangiGeneric.size());
        wrapperSource.append("\"\n");

        Slang::ComPtr<slang::IBlob> loadDiagBlob;
        m_module = m_session->loadModuleFromSourceString(module.c_str(), sourcePath.c_str(), wrapperSource.c_str(), loadDiagBlob.writeRef());
        if(m_module){
            const SlangInt32 entryCount = m_module->getDefinedEntryPointCount();
            for(SlangInt32 i = 0; i < entryCount; ++i){
                Slang::ComPtr<slang::IEntryPoint> ep;
                if(SLANG_FAILED(m_module->getDefinedEntryPoint(i, ep.writeRef())) || !ep)
                    continue;
                slang::FunctionReflection* const fnRefl = ep->getFunctionReflection();
                const char* const epName = fnRefl ? fnRefl->getName() : nullptr;
                if(!epName || epName[0] == '\0')
                    continue;
                AString<Core::Alloc::ScratchArena> fullAssetName(m_arena);
                fullAssetName.assign(root).append("/").append(moduleName).append("/");
                fullAssetName.append(epName);
                m_entryNamesById.emplace(Name(fullAssetName.c_str()), AString<Core::Alloc::ScratchArena>(epName, m_arena));
            }
        }
    }
    ~CompiledTestShaderLibrary()noexcept{
        m_entryNamesById.clear();
        m_module = nullptr;
        m_session.setNull();
        m_globalSession.setNull();
    }


public:
    [[nodiscard]] CompiledTestShaderLibraryView view()const noexcept;

    [[nodiscard]] b8 contains(const Name& shaderId)const noexcept(noexcept(m_entryNamesById.contains(shaderId))){ return m_entryNamesById.contains(shaderId); }

    [[nodiscard]] b8 initialized()const noexcept{
        return m_session && m_module != nullptr;
    }

    [[nodiscard]] Expected<Core::ShaderHandle> createShader(Core::GraphicsBackend::Device& device, const Name& shaderId, const Core::ShaderType::Enum shaderType)const{
        if(!initialized())
            return MakeUnexpected(Failure{});

        SlangStage stage = SLANG_STAGE_NONE;
        switch(shaderType){
        case Core::ShaderType::ComputeStage: stage = SLANG_STAGE_COMPUTE; break;
        case Core::ShaderType::VertexStage: stage = SLANG_STAGE_VERTEX; break;
        case Core::ShaderType::PixelStage: stage = SLANG_STAGE_FRAGMENT; break;
        case Core::ShaderType::MeshStage: stage = SLANG_STAGE_MESH; break;
        case Core::ShaderType::RayGenerationStage: stage = SLANG_STAGE_RAY_GENERATION; break;
        default:
            return MakeUnexpected(Failure{});
        }
        const auto entryIt = m_entryNamesById.find(shaderId);
        if(entryIt == m_entryNamesById.end())
            return MakeUnexpected(Failure{});

        const AString<Core::Alloc::ScratchArena>& entryNameZ = entryIt.value();
        const AStringView entryView(entryNameZ.data(), entryNameZ.size());
        Slang::ComPtr<slang::IEntryPoint> entryPoint;
        Slang::ComPtr<slang::IBlob> entryDiagBlob;
        if(SLANG_FAILED(m_module->findAndCheckEntryPoint(entryNameZ.c_str(), stage, entryPoint.writeRef(), entryDiagBlob.writeRef())) || !entryPoint)
            return MakeUnexpected(Failure{});

        slang::IComponentType* componentTypes[2] = { m_module, entryPoint.get() };
        Slang::ComPtr<slang::IComponentType> compositeProgram;
        Slang::ComPtr<slang::IBlob> compositeDiagBlob;
        if(SLANG_FAILED(m_session->createCompositeComponentType(componentTypes, 2, compositeProgram.writeRef(), compositeDiagBlob.writeRef())) || !compositeProgram)
            return MakeUnexpected(Failure{});

        Slang::ComPtr<slang::IComponentType> linkedProgram;
        Slang::ComPtr<slang::IBlob> linkDiagBlob;
        if(SLANG_FAILED(compositeProgram->link(linkedProgram.writeRef(), linkDiagBlob.writeRef())) || !linkedProgram)
            return MakeUnexpected(Failure{});

        Slang::ComPtr<slang::IBlob> spirvBlob;
        Slang::ComPtr<slang::IBlob> codeDiagBlob;
        if(SLANG_FAILED(linkedProgram->getEntryPointCode(0, 0, spirvBlob.writeRef(), codeDiagBlob.writeRef())) || !spirvBlob || spirvBlob->getBufferSize() == 0u || !spirvBlob->getBufferPointer())
            return MakeUnexpected(Failure{});

        const Span<const u8> spirvBytes(static_cast<const u8*>(spirvBlob->getBufferPointer()), spirvBlob->getBufferSize());
        return device.createShader(Core::ShaderDesc().setShaderType(Core::ShaderType::ToMask(shaderType)).setEntryName(entryView).setDebugName(shaderId), spirvBytes);
    }

    [[nodiscard]] Core::ComputePipelineHandle createBindlessComputePipeline(Core::GraphicsBackend::Device& device, const Core::BindingLayoutHandle& pushLayout, const Name& shaderId, const b8 includeAccelStruct)const{
        const auto& heap = device.getDescriptorHeap();
        if(!pushLayout || !heap.isInitialized() || (includeAccelStruct && !heap.hasAccelStructLayout()))
            return Core::ComputePipelineHandle();

        const auto shaderRes = createShader(device, shaderId, Core::ShaderType::ComputeStage);
        if(!shaderRes.has_value() || !shaderRes.value().valid())
            return Core::ComputePipelineHandle();

        Core::ComputePipelineDesc pipeDesc;
        pipeDesc.setComputeShader(shaderRes.value()).addBindingLayout(pushLayout).addBindingLayout(heap.getResourceLayout()).addBindingLayout(heap.getSamplerLayout());
        if(includeAccelStruct)
            pipeDesc.addBindingLayout(heap.getAccelStructLayout());
        const Expected<Core::ComputePipelineHandle> pipeRes = device.createComputePipeline(pipeDesc);
        if(!pipeRes.has_value())
            return Core::ComputePipelineHandle();
        return pipeRes.value();
    }


private:
    mutable Core::Alloc::ScratchArena m_arena;
    HashMap<Name, AString<Core::Alloc::ScratchArena>, Core::Alloc::ScratchArena, Hasher<Name>, EqualTo<Name>> m_entryNamesById;
    Slang::ComPtr<slang::IGlobalSession> m_globalSession;
    Slang::ComPtr<slang::ISession> m_session;
    slang::IModule* m_module = nullptr;
};

class CompiledTestShaderLibraryView final{
public:
    explicit CompiledTestShaderLibraryView(const CompiledTestShaderLibrary* lib = nullptr)noexcept
        : m_lib(lib)
    {}


public:
    [[nodiscard]] b8 contains(const Name& shaderId)const noexcept(noexcept(m_lib->contains(shaderId))){ return m_lib && m_lib->contains(shaderId); }

    [[nodiscard]] Core::ComputePipelineHandle createBindlessComputePipeline(Core::GraphicsBackend::Device& device, const Core::BindingLayoutHandle& pushLayout, const Name& shaderId, const b8 includeAccelStruct)const{
        return m_lib ? m_lib->createBindlessComputePipeline(device, pushLayout, shaderId, includeAccelStruct) : Core::ComputePipelineHandle();
    }


private:
    const CompiledTestShaderLibrary* m_lib = nullptr;
};

inline CompiledTestShaderLibraryView CompiledTestShaderLibrary::view()const noexcept{
    return CompiledTestShaderLibraryView(this);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

