// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/scratch.h>
#include <core/assets/manager.h>
#include <core/graphics/runtime/runtime.h>
#include <core/graphics/vulkan/backend_core_context.h>
#include <core/graphics/vulkan/backend_pipeline_state.h>
#include <core/perf/timing.h>
#include <core/task/cpu/scheduler.h>
#include <core/task/gpu/scheduler.h>
#include <global/filesystem/operations.h>
#include <global/gpu_span.h>
#include <tests/unit/graphics/resource_test_helpers.h>

#pragma push_macro("interface")
#undef interface
#include <slang.h>
#include <slang-com-ptr.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TestFallbackBinarySource final : public Core::Assets::IAssetBinarySource{
private:
    using EntryMap = HashMap<Name, Core::Assets::AssetBytes, Core::Assets::AssetArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit TestFallbackBinarySource(Core::Assets::AssetArena& arena)noexcept
        : m_arena(arena)
        , m_entries(0u, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    void put(const Name& virtualPath, const Span<const u8> bytes){
        Core::Assets::AssetBytes copy(m_arena);
        copy.assign(bytes.data(), bytes.data() + bytes.size());
        m_entries.insert_or_assign(virtualPath, Move(copy));
    }

    virtual b8 readAssetBinary(const Name& virtualPath, Core::Assets::AssetBytes& outBinary)const override{
        outBinary.clear();
        const auto found = m_entries.find(virtualPath);
        if(found == m_entries.end())
            return false;
        outBinary.assign(found->second.begin(), found->second.end());
        return true;
    }


private:
    Core::Assets::AssetArena& m_arena;
    EntryMap m_entries;
};

[[nodiscard]] inline b8 VisitAssetBinaryCopy(
    const Core::Assets::IAssetBinarySource& source,
    Core::Assets::AssetArena& arena,
    const Name& virtualPath,
    Core::Assets::AssetBytes& outBinary
){
    outBinary.clear();
    return source.visitAssetBinary(virtualPath, arena, &outBinary, [](void* const userData, const Span<const u8> bytes) -> b8{
        auto& dst = *static_cast<Core::Assets::AssetBytes*>(userData);
        dst.assign(bytes.data(), bytes.data() + bytes.size());
        return true;
    });
}

class PipelineCacheTestContext final : NoCopy{
public:
    explicit PipelineCacheTestContext(Core::Alloc::GlobalArena& arena)
        : m_allocator(arena)
        , m_timingRecorder(arena)
        , m_graphics(m_allocator, Core::SharedCpuTaskScheduler(), m_gpuTasks, m_timingRecorder)
        , m_vulkanContext(m_allocator, Core::SharedCpuTaskScheduler())
    {}


public:
    [[nodiscard]] Core::GraphicsRuntime& graphics()noexcept{ return m_graphics; }

    [[nodiscard]] Core::ComputePipelineHandle makeComputePipelineHandle(){
        return Core::ComputePipelineHandle(
            NewArenaObject<Core::GraphicsBackend::ComputePipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::ComputePipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }

    [[nodiscard]] Core::GraphicsPipelineHandle makeGraphicsPipelineHandle(){
        return Core::GraphicsPipelineHandle(
            NewArenaObject<Core::GraphicsBackend::GraphicsPipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::GraphicsPipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }

    [[nodiscard]] Core::MeshletPipelineHandle makeMeshletPipelineHandle(){
        return Core::MeshletPipelineHandle(
            NewArenaObject<Core::GraphicsBackend::MeshletPipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::MeshletPipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }

    [[nodiscard]] Core::RayTracingShaderTableHandle makeRayTracingShaderTableHandle(Core::Device& device){
        return Core::RayTracingShaderTableHandle(
            NewArenaObject<Core::GraphicsBackend::ShaderTable>(m_vulkanContext.objectArena, m_vulkanContext, device),
            Core::RayTracingShaderTableHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }


private:
    Core::GraphicsAllocator m_allocator;
    Core::Perf::TimingRecorder m_timingRecorder;
    Core::GpuTaskScheduler m_gpuTasks;
    Core::GraphicsRuntime m_graphics;
    Core::GraphicsBackend::VulkanContext m_vulkanContext;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TwoMipTex2DFixture final{
public:
    TwoMipTex2DFixture()noexcept{
        for(usize i = 0u; i < 16u; ++i)
            m_texels[i] = Float4(1.0f, 0.0f, 0.0f, 1.0f);
        for(usize i = 16u; i < 20u; ++i)
            m_texels[i] = Float4(0.0f, 1.0f, 0.0f, 1.0f);
        m_mips[0] = GpuCpuTextureMipLevel{ 0u, 4u, 4u, 1u, 4u, 16u };
        m_mips[1] = GpuCpuTextureMipLevel{ 16u, 2u, 2u, 1u, 2u, 4u };
    }


public:
    [[nodiscard]] GpuCpuTexture2D<const Float4> texture()const noexcept{
        return GpuCpuTexture2D<const Float4>(
            Span<const Float4>(m_texels.data(), m_texels.size()),
            4u,
            4u,
            4u,
            Span<const GpuCpuTextureMipLevel>(m_mips.data(), m_mips.size())
        );
    }

    [[nodiscard]] GpuCpuSampler trilinearSampler()const noexcept{
        return GpuCpuSampler(
            GpuCpuFilterMode::Linear,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            Float4U(0.0f, 0.0f, 0.0f, 0.0f),
            0.0f,
            0xffffffffu,
            GpuCpuFilterMode::Linear
        );
    }

    [[nodiscard]] GpuCpuSampler pointMipSampler()const noexcept{
        return GpuCpuSampler(
            GpuCpuFilterMode::Point,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            Float4U(0.0f, 0.0f, 0.0f, 0.0f),
            0.0f,
            0xffffffffu,
            GpuCpuFilterMode::Point
        );
    }


private:
    Array<Float4, 20u> m_texels{};
    Array<GpuCpuTextureMipLevel, 2u> m_mips{};
};

class HeadlessVulkanDeviceFixture final : NoCopy{
public:
    HeadlessVulkanDeviceFixture() = default;


public:
    [[nodiscard]] b8 initialized()const noexcept{ return m_session.initialized && m_session.device() != nullptr; }
    [[nodiscard]] Core::GraphicsBackend::Device& device()const noexcept{ return *MakeNotNull(m_session.device()); }


private:
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession m_session;
};

class CompiledTestShaderLibraryView;

class CompiledTestShaderLibrary final : NoCopy{
public:
    CompiledTestShaderLibrary()
        : m_arena(Name("tests/unit/ecs_graphics/slang_compile"))
        , m_entryNamesById(0u, Hasher<Name>(), EqualTo<Name>(), m_arena)
    {
#if defined(NWB_ECS_GRAPHICS_TEST_SLANGI_PATH)
        const ::Path<Core::Alloc::ScratchArena> slangiPath(m_arena, TStringView(FOUNDATION_TEXT(NWB_ECS_GRAPHICS_TEST_SLANGI_PATH)));
        const AString<Core::Alloc::ScratchArena> slangiGeneric = PathToGenericString<char>(m_arena, slangiPath);
        if(slangiGeneric.empty())
            return;
        const AString<Core::Alloc::ScratchArena> slangiDir = PathToGenericString<char>(m_arena, slangiPath.parentPath());

        SlangGlobalSessionDesc globalDesc{};
        globalDesc.structureSize = sizeof(SlangGlobalSessionDesc);
        globalDesc.apiVersion = SLANG_API_VERSION;
        globalDesc.minLanguageVersion = SLANG_LANGUAGE_VERSION_LATEST;
        globalDesc.enableGLSL = false;
        if(SLANG_FAILED(::slang_createGlobalSession2(&globalDesc, m_globalSession.writeRef())) || !m_globalSession)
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
        if(SLANG_FAILED(m_globalSession->parseCommandLineArguments(
            static_cast<int>(LengthOf(s_CompilerArgs)),
            s_CompilerArgs,
            &sessionDesc,
            auxAllocation.writeRef()
        )))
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
        m_module = m_session->loadModuleFromSourceString(
            "gpu_kernel_dispatcher_cases",
            "gpu_kernel_dispatcher_cases.slang",
            wrapperSource.c_str(),
            loadDiagBlob.writeRef()
        );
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
                fullAssetName.assign("tests/unit/ecs_graphics/gpu_kernel_dispatcher_cases/");
                fullAssetName.append(epName);
                m_entryNamesById.emplace(Name(fullAssetName.c_str()), AString<Core::Alloc::ScratchArena>(epName, m_arena));
            }
        }
#endif
    }

    ~CompiledTestShaderLibrary()noexcept{
        m_entryNamesById.clear();
        m_module = nullptr;
        m_session.setNull();
        m_globalSession.setNull();
    }


public:
    [[nodiscard]] CompiledTestShaderLibraryView view()const noexcept;

    [[nodiscard]] b8 initialized()const noexcept{
        return m_session && m_module != nullptr;
    }

    [[nodiscard]] Core::ComputePipelineHandle createBindlessComputePipeline(
        Core::GraphicsBackend::Device& device,
        const Core::BindingLayoutHandle& pushLayout,
        const Name& shaderId,
        const b8 includeAccelStruct
    )const{
        const auto& heap = device.getDescriptorHeap();
        if(!initialized() || !pushLayout || !heap.isInitialized() || (includeAccelStruct && !heap.hasAccelStructLayout()))
            return Core::ComputePipelineHandle();

        const auto entryIt = m_entryNamesById.find(shaderId);
        if(entryIt == m_entryNamesById.end())
            return Core::ComputePipelineHandle();

        const AString<Core::Alloc::ScratchArena>& entryNameZ = entryIt.value();
        const AStringView entryView(entryNameZ.data(), entryNameZ.size());
        Slang::ComPtr<slang::IEntryPoint> entryPoint;
        Slang::ComPtr<slang::IBlob> entryDiagBlob;
        if(SLANG_FAILED(m_module->findAndCheckEntryPoint(entryNameZ.c_str(), SLANG_STAGE_COMPUTE, entryPoint.writeRef(), entryDiagBlob.writeRef())) || !entryPoint)
            return Core::ComputePipelineHandle();

        slang::IComponentType* componentTypes[2] = { m_module, entryPoint.get() };
        Slang::ComPtr<slang::IComponentType> compositeProgram;
        Slang::ComPtr<slang::IBlob> compositeDiagBlob;
        if(SLANG_FAILED(m_session->createCompositeComponentType(componentTypes, 2, compositeProgram.writeRef(), compositeDiagBlob.writeRef())) || !compositeProgram)
            return Core::ComputePipelineHandle();

        Slang::ComPtr<slang::IComponentType> linkedProgram;
        Slang::ComPtr<slang::IBlob> linkDiagBlob;
        if(SLANG_FAILED(compositeProgram->link(linkedProgram.writeRef(), linkDiagBlob.writeRef())) || !linkedProgram)
            return Core::ComputePipelineHandle();

        Slang::ComPtr<slang::IBlob> spirvBlob;
        Slang::ComPtr<slang::IBlob> codeDiagBlob;
        if(
            SLANG_FAILED(linkedProgram->getEntryPointCode(0, 0, spirvBlob.writeRef(), codeDiagBlob.writeRef()))
            || !spirvBlob
            || spirvBlob->getBufferSize() == 0u
            || !spirvBlob->getBufferPointer()
        )
            return Core::ComputePipelineHandle();

        const Span<const u8> spirvBytes(static_cast<const u8*>(spirvBlob->getBufferPointer()), spirvBlob->getBufferSize());
        const Expected<Core::ShaderHandle> shaderRes = device.createShader(
            Core::ShaderDesc().setShaderType(Core::ShaderType::Compute).setEntryName(entryView).setDebugName(shaderId),
            spirvBytes
        );
        if(!shaderRes.has_value() || !shaderRes.value().valid())
            return Core::ComputePipelineHandle();

        Core::ComputePipelineDesc pipeDesc;
        pipeDesc.setComputeShader(shaderRes.value())
            .addBindingLayout(pushLayout)
            .addBindingLayout(heap.getResourceLayout())
            .addBindingLayout(heap.getSamplerLayout())
        ;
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

    [[nodiscard]] Core::ComputePipelineHandle createBindlessComputePipeline(
        Core::GraphicsBackend::Device& device,
        const Core::BindingLayoutHandle& pushLayout,
        const Name& shaderId,
        const b8 includeAccelStruct
    )const{
        return m_lib ? m_lib->createBindlessComputePipeline(device, pushLayout, shaderId, includeAccelStruct) : Core::ComputePipelineHandle();
    }


private:
    const CompiledTestShaderLibrary* m_lib = nullptr;
};

inline CompiledTestShaderLibraryView CompiledTestShaderLibrary::view()const noexcept{
    return CompiledTestShaderLibraryView(this);
}

template<typename BindFnT, typename CompleteFnT, typename FlushFnT>
[[nodiscard]] inline b8 ExecuteAsyncExternalCompletionTest(
    const BindFnT& bindFn,
    const CompleteFnT& onCompleteFn,
    const FlushFnT& flushFn
){
    auto& sched = Core::SharedCpuTaskScheduler();
    const auto extRes = sched.createExternalTask();
    if(!extRes.has_value())
        return false;
    const Core::CpuTaskHandle extHandle = extRes.value();
    if(!bindFn(extHandle, sched)){
        (void)sched.completeExternalTask(extHandle, true);
        return false;
    }

    const Array<Core::CpuTaskHandle, 1u> deps = { extHandle };
    const auto contRes = sched.submit(
        [&onCompleteFn]() -> void{
            onCompleteFn();
        },
        Core::CpuTaskOptions{},
        deps.data(),
        deps.size()
    );
    if(!contRes.has_value()){
        (void)sched.completeExternalTask(extHandle, true);
        return false;
    }

    if(!flushFn()){
        (void)sched.completeExternalTask(extHandle, true);
        sched.wait(contRes.value());
        return false;
    }

    sched.wait(contRes.value());
    return true;
}

class HeadlessGraphicsRuntimeFixture final : NoCopy{
public:
    HeadlessGraphicsRuntimeFixture()
        : m_arena(Name("tests/unit/ecs_graphics/headless_runtime"))
        , m_allocator(m_arena)
        , m_timingRecorder(m_arena)
        , m_graphics(m_allocator, Core::SharedCpuTaskScheduler(), m_gpuTasks, m_timingRecorder)
    {
        Core::GpuDescriptorHeapAbi abi{};
        abi.resourceSetIndex = 0u;
        abi.samplerSetIndex = 1u;
        abi.accelStructSetIndex = 2u;
        abi.sampledImageBinding = 0u;
        abi.storageImageBinding = 1u;
        abi.sampledBufferBinding = 2u;
        abi.storageBufferBinding = 3u;
        abi.uniformBufferBinding = 4u;
        abi.sampledImage2DArrayBinding = 5u;
        abi.sampledImage3DBinding = 6u;
        abi.sampledImage2DArrayUintBinding = 7u;
        abi.sampledImageCubeBinding = 8u;
        abi.sampledImage1DBinding = 9u;
        abi.sampledImage2DMSBinding = 10u;
        abi.sampledImageCubeArrayBinding = 11u;
        abi.samplerBinding = 0u;
        abi.accelStructBinding = 0u;
        m_graphics.setBindlessHeapAbi(abi);
        m_initialized = m_graphics.initHeadless();
    }

    ~HeadlessGraphicsRuntimeFixture()noexcept{
        (void)m_graphics.destroy();
    }


public:
    [[nodiscard]] CompiledTestShaderLibraryView view()const noexcept;

    [[nodiscard]] b8 initialized()const noexcept{ return m_initialized; }
    [[nodiscard]] Core::GraphicsRuntime& graphics()noexcept{ return m_graphics; }
    [[nodiscard]] Core::GraphicsBackend::Device& device()const noexcept{ return m_graphics.getDevice(); }


private:
    Core::Alloc::GlobalArena m_arena;
    Core::GraphicsAllocator m_allocator;
    Core::Perf::TimingRecorder m_timingRecorder;
    Core::GpuTaskScheduler m_gpuTasks;
    Core::GraphicsRuntime m_graphics;
    b8 m_initialized = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
