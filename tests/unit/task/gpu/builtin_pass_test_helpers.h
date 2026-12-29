// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <tests/unit/graphics/resource_test_helpers.h>

#include <core/graphics/rhi/framebuffer.h>
#include <core/graphics/rhi/pipeline.h>
#include <core/graphics/rhi/raytracing.h>
#include <core/graphics/rhi/shader.h>
#include <core/task/gpu/capture/command_ir.h>
#include <core/task/gpu/capture/command_ir_raster.h>
#include <core/task/gpu/compiler/compiler.h>
#include <core/task/gpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GpuBuiltinPassesUnitHelpers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 DetachDeviceAndFail(Core::GpuTaskScheduler& scheduler, Core::GraphicsBackend::Device& device)noexcept{
    if(!scheduler.detachDevice(device))
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuBuiltinPassesUnitHelpers: Failed to detach device from scheduler"));
    return false;
}


inline constexpr Array<u32, 70u> s_MinimalComputeSpirv = {{
    0x07230203u, 0x00010000u, 0x00070000u, 0x0000000Bu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0003000Eu, 0x00000000u, 0x00000001u,
    0x0005000Fu, 0x00000005u, 0x00000001u, 0x6E69616Du, 0x00000000u, 0x00060010u, 0x00000001u, 0x00000011u, 0x00000001u, 0x00000001u,
    0x00000001u, 0x00040047u, 0x00000002u, 0x00000006u, 0x00000004u, 0x00050048u, 0x00000003u, 0x00000000u, 0x00000023u, 0x00000000u,
    0x00030047u, 0x00000003u, 0x00000002u, 0x00020013u, 0x00000004u, 0x00030021u, 0x00000005u, 0x00000004u, 0x00040015u, 0x00000006u,
    0x00000020u, 0x00000000u, 0x0004002Bu, 0x00000006u, 0x00000007u, 0x00000004u, 0x0004001Cu, 0x00000002u, 0x00000006u, 0x00000007u,
    0x0003001Eu, 0x00000003u, 0x00000002u, 0x00040020u, 0x00000008u, 0x00000009u, 0x00000003u, 0x0004003Bu, 0x00000008u, 0x00000009u,
    0x00000009u, 0x00050036u, 0x00000004u, 0x00000001u, 0x00000000u, 0x00000005u, 0x000200F8u, 0x0000000Au, 0x000100FDu, 0x00010038u
}};

inline constexpr Array<u32, 142u> s_FullscreenTriangleVertexSpirv = {{
    0x07230203u, 0x00010000u, 0x00070000u, 0x0000001Cu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0003000Eu, 0x00000000u, 0x00000001u,
    0x0007000Fu, 0x00000000u, 0x00000001u, 0x6E69616Du, 0x00000000u, 0x00000002u, 0x00000003u, 0x00040047u, 0x00000002u, 0x0000000Bu,
    0x00000000u, 0x00040047u, 0x00000003u, 0x0000000Bu, 0x0000002Au, 0x00020013u, 0x00000004u, 0x00030021u, 0x00000005u, 0x00000004u,
    0x00030016u, 0x00000006u, 0x00000020u, 0x00040017u, 0x00000007u, 0x00000006u, 0x00000004u, 0x00040015u, 0x00000008u, 0x00000020u,
    0x00000001u, 0x00040020u, 0x00000009u, 0x00000003u, 0x00000007u, 0x00040020u, 0x0000000Au, 0x00000001u, 0x00000008u, 0x0004003Bu,
    0x00000009u, 0x00000002u, 0x00000003u, 0x0004003Bu, 0x0000000Au, 0x00000003u, 0x00000001u, 0x0004002Bu, 0x00000006u, 0x0000000Bu,
    0x00000000u, 0x0004002Bu, 0x00000006u, 0x0000000Cu, 0x3F800000u, 0x0004002Bu, 0x00000008u, 0x0000000Du, 0x00000001u, 0x0004002Bu,
    0x00000008u, 0x0000000Eu, 0x00000002u, 0x0004002Bu, 0x00000006u, 0x0000000Fu, 0xBF800000u, 0x0004002Bu, 0x00000006u, 0x00000010u,
    0x40800000u, 0x00050036u, 0x00000004u, 0x00000001u, 0x00000000u, 0x00000005u, 0x000200F8u, 0x00000011u, 0x0004003Du, 0x00000008u,
    0x00000012u, 0x00000003u, 0x000500C7u, 0x00000008u, 0x00000013u, 0x00000012u, 0x0000000Du, 0x000500C3u, 0x00000008u, 0x00000014u,
    0x00000012u, 0x0000000Du, 0x0004006Fu, 0x00000006u, 0x00000015u, 0x00000013u, 0x0004006Fu, 0x00000006u, 0x00000016u, 0x00000014u,
    0x00050085u, 0x00000006u, 0x00000017u, 0x00000015u, 0x00000010u, 0x00050085u, 0x00000006u, 0x00000018u, 0x00000016u, 0x00000010u,
    0x00050081u, 0x00000006u, 0x00000019u, 0x00000017u, 0x0000000Fu, 0x00050081u, 0x00000006u, 0x0000001Au, 0x00000018u, 0x0000000Fu,
    0x00070050u, 0x00000007u, 0x0000001Bu, 0x00000019u, 0x0000001Au, 0x0000000Bu, 0x0000000Cu, 0x0003003Eu, 0x00000002u, 0x0000001Bu,
    0x000100FDu, 0x00010038u
}};

inline constexpr Array<u32, 70u> s_SolidGreenFragmentSpirv = {{
    0x07230203u, 0x00010000u, 0x00070000u, 0x0000000Cu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0003000Eu, 0x00000000u, 0x00000001u,
    0x0006000Fu, 0x00000004u, 0x00000001u, 0x6E69616Du, 0x00000000u, 0x00000002u, 0x00030010u, 0x00000001u, 0x00000007u, 0x00040047u,
    0x00000002u, 0x0000001Eu, 0x00000000u, 0x00020013u, 0x00000003u, 0x00030021u, 0x00000004u, 0x00000003u, 0x00030016u, 0x00000005u,
    0x00000020u, 0x00040017u, 0x00000006u, 0x00000005u, 0x00000004u, 0x00040020u, 0x00000007u, 0x00000003u, 0x00000006u, 0x0004003Bu,
    0x00000007u, 0x00000002u, 0x00000003u, 0x0004002Bu, 0x00000005u, 0x00000008u, 0x00000000u, 0x0004002Bu, 0x00000005u, 0x00000009u,
    0x3F800000u, 0x0007002Cu, 0x00000006u, 0x0000000Au, 0x00000008u, 0x00000009u, 0x00000008u, 0x00000009u, 0x00050036u, 0x00000003u,
    0x00000001u, 0x00000000u, 0x00000004u, 0x000200F8u, 0x0000000Bu, 0x0003003Eu, 0x00000002u, 0x0000000Au, 0x000100FDu, 0x00010038u
}};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 VerifyImportMeshletAndRayTracingPipelines(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::GpuTaskGraph graph(session.allocator.getObjectArena());

    const auto metaMeshlet = graph.importPipeline(
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/meshlet_meta"))
            .setMarkerLabel(AStringView("Meshlet Meta"))
            .setType(Core::GpuGraphPipelineType::Meshlet)
    );
    const auto metaRt = graph.importPipeline(
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/rt_meta"))
            .setMarkerLabel(AStringView("RT Meta"))
            .setType(Core::GpuGraphPipelineType::RayTracing)
    );
    if(!metaMeshlet || !metaRt)
        return false;

    {
        const Core::GpuTaskGraph::DeclarationReadView views(graph);
        if(views.hasMeshletPipeline(*metaMeshlet) || views.hasRayTracingPipeline(*metaRt))
            return false;
        if(views.borrowMeshletPipeline(*metaMeshlet).has_value() || views.borrowRayTracingPipeline(*metaRt).has_value())
            return false;
        if(views.pipelineTypeAt(metaMeshlet->index) != Core::GpuGraphPipelineType::Meshlet)
            return false;
        if(views.pipelineTypeAt(metaRt->index) != Core::GpuGraphPipelineType::RayTracing)
            return false;
    }

    Core::MeshletPipelineHandle nullMeshlet;
    if(graph.importMeshletPipeline(
        nullMeshlet,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/null_meshlet"))
            .setMarkerLabel(AStringView("Null Meshlet"))
            .setType(Core::GpuGraphPipelineType::Meshlet)
    ))
        return false;

    Core::RayTracingPipelineHandle nullRt;
    if(graph.importRayTracingPipeline(
        nullRt,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/null_rt"))
            .setMarkerLabel(AStringView("Null RT"))
            .setType(Core::GpuGraphPipelineType::RayTracing)
    ))
        return false;

    Core::BindingLayoutDesc pushLayoutDesc(session.allocator.getObjectArena());
    pushLayoutDesc.setVisibility(Core::ShaderType::Compute).addItem(Core::BindingLayoutItem::PushConstants(0u, 16u));
    auto computeShader = device->createShader(
        Core::ShaderDesc().setShaderType(Core::ShaderType::Compute).setEntryName(AStringView("main")).setDebugName(Name("tests/gpu_builtin/minimal_cs")),
        s_MinimalComputeSpirv
    );
    auto computeLayout = device->createBindingLayout(pushLayoutDesc);
    if(!computeShader || !computeLayout)
        return false;

    Core::ComputePipelineDesc computePipeDesc;
    computePipeDesc.setComputeShader(*computeShader).addBindingLayout(*computeLayout);
    auto computePipe = device->createComputePipeline(computePipeDesc);
    if(!computePipe)
        return false;

    const auto importedCompute = graph.importComputePipeline(
        *computePipe,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/live_compute"))
            .setMarkerLabel(AStringView("Live Compute"))
            .setType(Core::GpuGraphPipelineType::Compute)
    );
    if(!importedCompute)
        return false;
    {
        const Core::GpuTaskGraph::DeclarationReadView computeViews(graph);
        if(
            !computeViews.hasComputePipeline(*importedCompute)
            || computeViews.hasGraphicsPipeline(*importedCompute)
            || computeViews.hasMeshletPipeline(*importedCompute)
            || computeViews.hasRayTracingPipeline(*importedCompute)
        )
            return false;
    }

    const auto dedupCompute = graph.importComputePipeline(
        *computePipe,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/live_compute"))
            .setMarkerLabel(AStringView("Live Compute"))
            .setType(Core::GpuGraphPipelineType::Compute)
    );
    if(!dedupCompute || *dedupCompute != *importedCompute)
        return false;

    if(graph.importComputePipeline(
        *computePipe,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/live_compute_dup"))
            .setMarkerLabel(AStringView("Live Compute Dup"))
            .setType(Core::GpuGraphPipelineType::Compute)
    ))
        return false;

    if(graph.importMeshletPipeline(
        nullMeshlet,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/wrong_type_meshlet"))
            .setMarkerLabel(AStringView("Wrong Type Meshlet"))
            .setType(Core::GpuGraphPipelineType::Graphics)
    ))
        return false;

    return true;
}

[[nodiscard]] inline b8 VerifyBuiltinReadbackBufferAndTextureTasksWithAsyncContinuation(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::BufferDesc gpuBufDesc;
    gpuBufDesc.setByteSize(64u).setCanHaveUAVs(true).setDebugName(Name("tests/gpu_builtin/rb_src_buf"));
    Core::BufferDesc stagingReadDesc;
    stagingReadDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_builtin/rb_staging_buf"));
    Core::BufferDesc nonReadDesc;
    nonReadDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::None).setDebugName(Name("tests/gpu_builtin/rb_nonread_buf"));

    Core::TextureDesc texDesc;
    texDesc.setWidth(4u)
        .setHeight(4u)
        .setFormat(Core::Format::RGBA8_UNORM)
        .setIsUAV(true)
        .setName(Name("tests/gpu_builtin/rb_src_tex"));
    Core::TextureDesc stagingTexDesc;
    stagingTexDesc.setWidth(4u)
        .setHeight(4u)
        .setFormat(Core::Format::RGBA8_UNORM)
        .setName(Name("tests/gpu_builtin/rb_staging_tex"));

    auto gpuBuf = device->createBuffer(gpuBufDesc);
    auto stagingReadBuf = device->createBuffer(stagingReadDesc);
    auto nonReadBuf = device->createBuffer(nonReadDesc);
    auto gpuTex = device->createTexture(texDesc);
    auto stagingReadTex = device->createStagingTexture(stagingTexDesc, Core::CpuAccessMode::Read);
    auto stagingNoneTex = device->createStagingTexture(stagingTexDesc, Core::CpuAccessMode::Write);
    if(!gpuBuf || !stagingReadBuf || !nonReadBuf || !gpuTex || !stagingReadTex || !stagingNoneTex)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    const auto bufRes = graph.importBuffer(
        *gpuBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_builtin/rb_buf"))
            .setMarkerLabel(AStringView("RB Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Common)
    );
    const auto nonReadRes = graph.importBuffer(
        *nonReadBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_builtin/rb_nonread"))
            .setMarkerLabel(AStringView("RB NonRead"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Common)
    );
    const auto texRes = graph.importTexture(
        *gpuTex,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_builtin/rb_tex"))
            .setMarkerLabel(AStringView("RB Tex"))
            .setType(Core::GpuGraphResourceType::Texture)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!bufRes || !nonReadRes || !texRes)
        return false;

    Core::GpuTaskResourceUse bogusUse{
        .resource = *bufRes,
        .range = {},
        .requiredState = Core::ResourceStates::CopySource,
        .access = Core::GpuTaskResourceAccess::Read,
    };
    if(graph.addReadbackBufferTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_builtin/rb_invalid_caller_use"))
            .setMarkerLabel(AStringView("Invalid Caller Use"))
            .setResourceUses(Span<const Core::GpuTaskResourceUse>(&bogusUse, 1u)),
        Core::GpuReadbackBufferTaskDesc()
            .setSource(*bufRes)
            .setStagingBuffer(*stagingReadBuf)
            .setDataSizeBytes(16u)
    ))
        return false;

    if(graph.addReadbackBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rb_invalid_nonread")).setMarkerLabel(AStringView("Invalid NonRead")),
        Core::GpuReadbackBufferTaskDesc()
            .setSource(*bufRes)
            .setStagingBuffer(*nonReadBuf)
            .setDataSizeBytes(16u)
    ))
        return false;

    if(graph.addReadbackBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rb_invalid_oob")).setMarkerLabel(AStringView("Invalid OOB")),
        Core::GpuReadbackBufferTaskDesc()
            .setSource(*bufRes)
            .setSourceOffsetBytes(48u)
            .setStagingBuffer(*stagingReadBuf)
            .setDataSizeBytes(32u)
    ))
        return false;

    if(graph.addReadbackTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rb_invalid_tex_access")).setMarkerLabel(AStringView("Invalid Tex Access")),
        Core::GpuReadbackTextureTaskDesc()
            .setSource(*texRes)
            .setStagingTexture(*stagingNoneTex)
    ))
        return false;

    Core::QueueSubmissionToken clearBufToken;
    Core::GpuClearBufferTaskDesc clearBufDesc;
    clearBufDesc.destination = *bufRes;
    clearBufDesc.clearValue = 0x13572468u;
    clearBufDesc.publishAcceptedToken(clearBufToken);
    const auto clearBufTask = graph.addClearBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/clear_buf")).setMarkerLabel(AStringView("Clear Buf")),
        clearBufDesc
    );
    if(!clearBufTask)
        return false;

    Core::QueueSubmissionToken rbBufToken;
    Core::GpuReadbackBufferTaskDesc rbBufDesc;
    rbBufDesc.setSource(*bufRes)
        .setSourceOffsetBytes(0u)
        .setStagingBuffer(*stagingReadBuf)
        .setDestinationOffsetBytes(0u)
        .setDataSizeBytes(64u)
        .publishAcceptedToken(rbBufToken);
    const auto rbBufTask = graph.addReadbackBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/readback_buf")).setMarkerLabel(AStringView("Readback Buf")),
        rbBufDesc
    );
    if(!rbBufTask)
        return false;

    Core::GpuClearTextureTaskDesc clearTexDesc;
    clearTexDesc.destination = *texRes;
    clearTexDesc.valueType = Core::GpuClearTextureTaskValueType::Float;
    clearTexDesc.floatValue = Core::Color(1.f, 0.f, 0.f, 1.f);
    const auto clearTexTask = graph.addClearTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/clear_tex")).setMarkerLabel(AStringView("Clear Tex")),
        clearTexDesc
    );
    if(!clearTexTask)
        return false;

    Core::QueueSubmissionToken rbTexToken;
    Core::GpuReadbackTextureTaskDesc rbTexDesc;
    rbTexDesc.setSource(*texRes)
        .setSourceSlice(Core::TextureSlice())
        .setStagingTexture(*stagingReadTex)
        .setDestinationSlice(Core::TextureSlice())
        .publishAcceptedToken(rbTexToken);
    const auto rbTexTask = graph.addReadbackTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/readback_tex")).setMarkerLabel(AStringView("Readback Tex")),
        rbTexDesc
    );
    if(!rbTexTask)
        return false;

    if(!gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    if(!gpuScheduler.executeGraph(Core::GpuTaskGraphNormalExecutionDesc{}, graph, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    const Core::GpuCompiledGraph::ReadView planView(compiled);
    Core::CpuTaskScope scope(session.cpuScheduler);
    const auto bufDone = gpuScheduler.createTaskCompletionTask(planView, transaction, *rbBufTask, &scope);
    const auto texDone = gpuScheduler.createTaskCompletionTask(planView, transaction, *rbTexTask, &scope);
    if(!bufDone || !texDone)
        return DetachDeviceAndFail(gpuScheduler, *device);

    Atomic<b8> bufVerified{ false };
    Atomic<b8> texVerified{ false };
    const auto bufCont = scope.submit([device, stagingBuf = *stagingReadBuf, &bufVerified]()noexcept{
        Array<u32, 16u> words{};
        if(!device->readMappedBuffer(*stagingBuf, words, 0u))
            return;
        for(const u32 word : words){
            if(word != 0x13572468u)
                return;
        }
        bufVerified.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &(*bufDone), 1u);

    const auto texCont = scope.submit([device, stagingTex = *stagingReadTex, &texVerified]()noexcept{
        Array<u32, 16u> pixels{};
        if(!device->readStagingTexture(*stagingTex, Core::TextureSlice(), pixels, 4u * sizeof(u32), 4u))
            return;
        for(const u32 rgba : pixels){
            if(rgba != 0xFF0000FFu)
                return;
        }
        texVerified.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &(*texDone), 1u);

    if(!bufCont || !texCont)
        return DetachDeviceAndFail(gpuScheduler, *device);

    scope.wait();
    const b8 detached = gpuScheduler.detachDevice(*device);
    return detached && clearBufToken.valid() && rbBufToken.valid() && rbTexToken.valid() && bufVerified.load(MemoryOrder::acquire) && texVerified.load(MemoryOrder::acquire);
}

[[nodiscard]] inline b8 VerifyBuiltinComputePassDirectIndirectAndCommandIrReplay(){
    if(Core::GpuCommandIrWireOpcode::kCount != 17u || Core::s_GpuCommandIrStreamVersion != 6u)
        return false;

    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::GpuDescriptorHeap& heap = device->getDescriptorHeap();
    if(!heap.isInitialized())
        return false;

    Core::BindingLayoutDesc pushLayoutDesc(session.allocator.getObjectArena());
    pushLayoutDesc.setVisibility(Core::ShaderType::Compute).addItem(Core::BindingLayoutItem::PushConstants(0u, 16u));
    auto shader = device->createShader(
        Core::ShaderDesc().setShaderType(Core::ShaderType::Compute).setEntryName(AStringView("main")).setDebugName(Name("tests/gpu_builtin/compute_cs")),
        s_MinimalComputeSpirv
    );
    auto pushLayout = device->createBindingLayout(pushLayoutDesc);
    if(!shader || !pushLayout)
        return false;

    Core::ComputePipelineDesc pipeDesc;
    pipeDesc.setComputeShader(*shader)
        .addBindingLayout(*pushLayout)
        .addBindingLayout(heap.getResourceLayout())
        .addBindingLayout(heap.getSamplerLayout());
    auto pipeline = device->createComputePipeline(pipeDesc);
    if(!pipeline)
        return false;

    Core::BufferDesc indirectBufDesc;
    indirectBufDesc.setByteSize(64u).setIsDrawIndirectArgs(true).setDebugName(Name("tests/gpu_builtin/compute_indirect_buf"));
    auto indirectBuf = device->createBuffer(indirectBufDesc);
    if(!indirectBuf)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    const auto pipeRes = graph.importComputePipeline(
        *pipeline,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/compute_pipe"))
            .setMarkerLabel(AStringView("Compute Pipe"))
            .setType(Core::GpuGraphPipelineType::Compute)
    );
    const auto indirectRes = graph.importBuffer(
        *indirectBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_builtin/indirect_buf"))
            .setMarkerLabel(AStringView("Indirect Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Common)
    );
    if(!pipeRes || !indirectRes)
        return false;

    const Core::DispatchIndirectArguments indirectArgs{ .groupsX = 1u, .groupsY = 1u, .groupsZ = 1u };
    const auto uploadBlob = graph.copyUploadValue(indirectArgs);
    if(!uploadBlob)
        return false;

    const auto uploadTask = graph.addUploadBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/upload_indirect")).setMarkerLabel(AStringView("Upload Indirect")),
        Core::GpuUploadBufferTaskDesc{
            .source = *uploadBlob,
            .destination = *indirectRes,
            .destinationOffsetBytes = 0u,
            .finalState = Core::ResourceStates::IndirectArgument,
        });
    if(!uploadTask)
        return false;

    if(graph.addComputePassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/invalid_zero_dispatch")).setMarkerLabel(AStringView("Zero Dispatch")),
        Core::GpuComputePassTaskDesc().setPipeline(*pipeRes).setDispatch(0u, 1u, 1u)
    ))
        return false;

    const Array<u32, 4u> pushValues = {{ 1u, 2u, 3u, 4u }};
    Core::QueueSubmissionToken directToken;
    Core::GpuComputePassTaskDesc directDesc;
    directDesc.setPipeline(*pipeRes)
        .setDescriptorHeap(heap)
        .setPushValue(pushValues)
        .setDispatch(1u, 1u, 1u)
        .publishAcceptedToken(directToken);
    const auto directTask = graph.addComputePassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/direct_compute")).setMarkerLabel(AStringView("Direct Compute")),
        directDesc
    );

    Core::QueueSubmissionToken indirectToken;
    Core::GpuComputePassTaskDesc indirectDesc;
    indirectDesc.setPipeline(*pipeRes)
        .setDescriptorHeap(heap)
        .setPushValue(pushValues)
        .setDispatchIndirect(*indirectRes, 0u)
        .publishAcceptedToken(indirectToken);
    const auto indirectTask = graph.addComputePassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/indirect_compute")).setMarkerLabel(AStringView("Indirect Compute")),
        indirectDesc
    );
    if(!directTask || !indirectTask)
        return false;

    if(!gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    Core::GpuCommandIrCapture capture(session.allocator.getObjectArena());
    Core::GpuTaskGraphNormalExecutionDesc execDesc;
    execDesc.commandIrCapture = &capture;
    if(!gpuScheduler.executeGraph(execDesc, graph, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    if(!gpuScheduler.wait() || !directToken.valid() || !indirectToken.valid())
        return DetachDeviceAndFail(gpuScheduler, *device);

    const Core::GpuCommandIrCaptureCheckpoint beforeAppendCheckpoint = capture.checkpoint();
    u32 seenSetCompute = 0u;
    u32 seenBindComputeHeap = 0u;
    u32 seenPushConstants = 0u;
    u32 seenDispatch = 0u;
    u32 seenDispatchIndirect = 0u;

    const Core::GpuTaskGraph::DeclarationReadView declView(graph);
    const Core::GpuCompiledGraph::ReadView planView(compiled);
    const auto ownedStream = capture.exportOwned(session.allocator.getObjectArena());
    if(!ownedStream)
        return DetachDeviceAndFail(gpuScheduler, *device);

    Core::GpuCommandIrStreamReader reader(ownedStream->bytes());
    for(;;){
        const auto rec = reader.next();
        if(!rec){
            if(rec.error() != Core::GpuCommandIrStreamReadStatus::End)
                return DetachDeviceAndFail(gpuScheduler, *device);
            break;
        }
        switch(rec->opcode){
        case Core::GpuCommandIrWireOpcode::SetComputeState:
            ++seenSetCompute;
            break;
        case Core::GpuCommandIrWireOpcode::BindComputeHeap:
            ++seenBindComputeHeap;
            break;
        case Core::GpuCommandIrWireOpcode::SetPushConstants:
            ++seenPushConstants;
            break;
        case Core::GpuCommandIrWireOpcode::Dispatch:
            ++seenDispatch;
            break;
        case Core::GpuCommandIrWireOpcode::DispatchIndirect:
            ++seenDispatchIndirect;
            break;
        default:
            break;
        }
    }
    if(seenSetCompute != 2u || seenBindComputeHeap != 2u || seenPushConstants != 2u || seenDispatch != 1u || seenDispatchIndirect != 1u)
        return DetachDeviceAndFail(gpuScheduler, *device);

    const auto directPacket = planView.packetForTask(*directTask);
    const auto indirectPacket = planView.packetForTask(*indirectTask);
    if(!directPacket.valid() || !indirectPacket.valid())
        return DetachDeviceAndFail(gpuScheduler, *device);

    const auto directPreflight = Core::PreflightGpuCommandIrPacket(*ownedStream, declView, planView, directPacket);
    const auto indirectPreflight = Core::PreflightGpuCommandIrPacket(*ownedStream, declView, planView, indirectPacket);
    if(!directPreflight.valid() || !indirectPreflight.valid())
        return DetachDeviceAndFail(gpuScheduler, *device);

    const auto directQueue = planView.packet(directPacket).plan->queue;
    auto replayCmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(directQueue));
    if(!replayCmd)
        return DetachDeviceAndFail(gpuScheduler, *device);
    (*replayCmd)->open();
    const auto directReplay = Core::ReplayGpuCommandIrPacket(*ownedStream, declView, planView, directPacket, **replayCmd);
    if(!directReplay.valid()){
        (*replayCmd)->close();
        return DetachDeviceAndFail(gpuScheduler, *device);
    }
    if(indirectPacket != directPacket){
        (*replayCmd)->close();
        const auto indirectQueue = planView.packet(indirectPacket).plan->queue;
        auto indirectReplayCmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(indirectQueue));
        if(!indirectReplayCmd)
            return DetachDeviceAndFail(gpuScheduler, *device);
        (*indirectReplayCmd)->open();
        const auto indirectReplay = Core::ReplayGpuCommandIrPacket(*ownedStream, declView, planView, indirectPacket, **indirectReplayCmd);
        (*indirectReplayCmd)->close();
        if(!indirectReplay.valid())
            return DetachDeviceAndFail(gpuScheduler, *device);
    }
    else{
        (*replayCmd)->close();
    }

    const usize ownerCountBefore = capture.owners() ? capture.owners()->computeStateOwners.size() : 0u;
    const usize heapCountBefore = capture.owners() ? capture.owners()->computeHeapOwners.size() : 0u;
    const Core::GpuPhysicalQueueId anyQueue = directQueue;
    Core::GpuCommandIrComputeStateDesc extraState;
    extraState.pipeline = *pipeRes;
    extraState.pipelineOwner = *pipeline;
    if(!capture.captureSetComputeState(*directTask, directPacket, anyQueue, extraState))
        return false;
    if(!capture.captureBindComputeHeap(heap, *directTask, directPacket, anyQueue, *pipeRes, *pipeline))
        return false;
    if(!capture.rollback(beforeAppendCheckpoint))
        return false;
    const usize ownerCountAfter = capture.owners() ? capture.owners()->computeStateOwners.size() : 0u;
    const usize heapCountAfter = capture.owners() ? capture.owners()->computeHeapOwners.size() : 0u;
    if(ownerCountAfter != ownerCountBefore || heapCountAfter != heapCountBefore)
        return DetachDeviceAndFail(gpuScheduler, *device);

    return gpuScheduler.detachDevice(*device);
}

[[nodiscard]] inline b8 VerifyBuiltinGraphicsAndMeshletTasks(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::GpuDescriptorHeap& heap = device->getDescriptorHeap();
    if(!heap.isInitialized())
        return false;

    Core::TextureDesc rtTexDesc;
    rtTexDesc.setWidth(8u)
        .setHeight(8u)
        .setFormat(Core::Format::RGBA8_UNORM)
        .setIsRenderTarget(true)
        .setName(Name("tests/gpu_builtin/gfx_color_rt"));
    Core::TextureDesc stagingTexDesc;
    stagingTexDesc.setWidth(8u)
        .setHeight(8u)
        .setFormat(Core::Format::RGBA8_UNORM)
        .setName(Name("tests/gpu_builtin/gfx_color_staging"));

    auto colorTex = device->createTexture(rtTexDesc);
    auto stagingTex = device->createStagingTexture(stagingTexDesc, Core::CpuAccessMode::Read);
    auto vs = device->createShader(
        Core::ShaderDesc().setShaderType(Core::ShaderType::Vertex).setEntryName(AStringView("main")).setDebugName(Name("tests/gpu_builtin/fullscreen_vs")),
        s_FullscreenTriangleVertexSpirv
    );
    auto fs = device->createShader(
        Core::ShaderDesc().setShaderType(Core::ShaderType::Pixel).setEntryName(AStringView("main")).setDebugName(Name("tests/gpu_builtin/solid_green_fs")),
        s_SolidGreenFragmentSpirv
    );
    if(!colorTex || !stagingTex || !vs || !fs)
        return false;

    Core::FramebufferDesc fbDesc;
    fbDesc.addColorAttachment(colorTex->get());
    auto framebuffer = device->createFramebuffer(fbDesc);
    if(!framebuffer)
        return false;

    Core::BindingLayoutDesc gfxLayoutDesc(session.allocator.getObjectArena());
    gfxLayoutDesc.setVisibility(Core::ShaderType::AllGraphics).addItem(Core::BindingLayoutItem::PushConstants(0u, 16u));
    auto gfxPushLayout = device->createBindingLayout(gfxLayoutDesc);
    if(!gfxPushLayout)
        return false;

    Core::GraphicsPipelineDesc gfxPipeDesc;
    Core::RenderState renderState;
    renderState.rasterState.setCullMode(Core::RasterCullMode::None);
    renderState.depthStencilState.disableDepthTest().disableDepthWrite();
    gfxPipeDesc.setVertexShader(*vs)
        .setPixelShader(*fs)
        .setRenderState(renderState)
        .addBindingLayout(*gfxPushLayout)
        .addBindingLayout(heap.getResourceLayout())
        .addBindingLayout(heap.getSamplerLayout());
    auto gfxPipe = device->createGraphicsPipeline(gfxPipeDesc, (*framebuffer)->getFramebufferInfo());
    if(!gfxPipe)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    const auto colorRes = graph.importTexture(
        *colorTex,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_builtin/gfx_color_res"))
            .setMarkerLabel(AStringView("Gfx Color"))
            .setType(Core::GpuGraphResourceType::Texture)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    const auto gfxPipeRes = graph.importGraphicsPipeline(
        *gfxPipe,
        Core::GpuGraphPipelineDesc()
            .setIdentity(Name("tests/gpu_builtin/gfx_pipe"))
            .setMarkerLabel(AStringView("Gfx Pipe"))
            .setType(Core::GpuGraphPipelineType::Graphics)
    );
    if(!colorRes || !gfxPipeRes)
        return false;

    if(graph.addGraphicsPassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/gfx_invalid_indexed")).setMarkerLabel(AStringView("Invalid Indexed")),
        Core::GpuGraphicsPassTaskDesc()
            .setPipeline(*gfxPipeRes)
            .setFramebuffer(*framebuffer)
            .setDrawIndexed(Core::DrawArguments().setVertexCount(3u))
    ))
        return false;

    if(graph.addMeshletPassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/meshlet_invalid_pipe")).setMarkerLabel(AStringView("Invalid Meshlet")),
        Core::GpuMeshletPassTaskDesc()
            .setPipeline(*gfxPipeRes)
            .setFramebuffer(*framebuffer)
            .setDispatchMesh(1u, 1u, 1u)
    ))
        return false;

    if(graph.addRayTracingPassTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rt_invalid_null_table")).setMarkerLabel(AStringView("Invalid RT")),
        Core::GpuRayTracingPassTaskDesc().setDispatchDimensions(1u, 1u, 1u)
    ))
        return false;

    Core::GpuTaskResourceUse colorTargetUse{
        .resource = *colorRes,
        .range = {},
        .requiredState = Core::ResourceStates::RenderTarget,
        .access = Core::GpuTaskResourceAccess::Write,
    };
    Core::QueueSubmissionToken gfxToken;
    Core::GpuGraphicsPassTaskDesc gfxPassDesc;
    gfxPassDesc.setPipeline(*gfxPipeRes)
        .setFramebuffer(*framebuffer)
        .setDescriptorHeap(heap)
        .setDraw(Core::DrawArguments().setVertexCount(3u))
        .publishAcceptedToken(gfxToken);
    const auto gfxTask = graph.addGraphicsPassTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_builtin/gfx_fullscreen_green"))
            .setMarkerLabel(AStringView("Gfx Fullscreen Green"))
            .setResourceUses(Span<const Core::GpuTaskResourceUse>(&colorTargetUse, 1u)),
        gfxPassDesc
    );
    if(!gfxTask)
        return false;

    Core::QueueSubmissionToken rbToken;
    Core::GpuReadbackTextureTaskDesc rbDesc;
    rbDesc.setSource(*colorRes)
        .setSourceSlice(Core::TextureSlice())
        .setStagingTexture(*stagingTex)
        .setDestinationSlice(Core::TextureSlice())
        .publishAcceptedToken(rbToken);
    const auto rbTask = graph.addReadbackTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/gfx_readback")).setMarkerLabel(AStringView("Gfx Readback")),
        rbDesc
    );
    if(!rbTask)
        return false;

    if(!gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    if(!gpuScheduler.executeGraph(Core::GpuTaskGraphNormalExecutionDesc{}, graph, compiled, recorded, transaction))
        return DetachDeviceAndFail(gpuScheduler, *device);

    const Core::GpuCompiledGraph::ReadView gfxPlanView(compiled);
    Core::CpuTaskScope scope(session.cpuScheduler);
    const auto rbDone = gpuScheduler.createTaskCompletionTask(gfxPlanView, transaction, *rbTask, &scope);
    if(!rbDone)
        return DetachDeviceAndFail(gpuScheduler, *device);

    Atomic<b8> greenVerified{ false };
    const auto rbCont = scope.submit([device, stagingTex = *stagingTex, &greenVerified]()noexcept{
        Array<u32, 64u> pixels{};
        if(!device->readStagingTexture(*stagingTex, Core::TextureSlice(), pixels, 8u * sizeof(u32), 8u))
            return;
        for(const u32 rgba : pixels){
            if(rgba != 0xFF00FF00u)
                return;
        }
        greenVerified.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &(*rbDone), 1u);
    if(!rbCont)
        return DetachDeviceAndFail(gpuScheduler, *device);

    scope.wait();
    if(!gpuScheduler.wait() || !gfxToken.valid() || !rbToken.valid() || !greenVerified.load(MemoryOrder::acquire))
        return DetachDeviceAndFail(gpuScheduler, *device);

    return gpuScheduler.detachDevice(*device);
}

[[nodiscard]] inline b8 VerifySchedulingRecoversAfterConflictingPlanRead(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::GpuTaskScheduler scheduler(*device);
    Core::GraphicsArena& arena = session.allocator.getObjectArena();
    Core::GpuTaskGraph graph(arena);
    Core::GpuTaskGraphAnalysis analysis(arena);
    Core::GpuTaskGraphQueueAssignments assignments(arena);
    Core::GpuCompiledGraph first(arena);
    Core::GpuCompiledGraph second(arena);
    Core::GpuRecordedGraph recorded(arena);
    Core::GpuGraphSubmissionTransaction transaction(arena);
    if(!graph.addTask(Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/plan_read")).setMarkerLabel(AStringView("Plan Read"))))
        return DetachDeviceAndFail(scheduler, *device);

    Core::GpuTaskGraphCompileOptions options;
    options.allowMetadataOnlyTasks = true;
    const auto schedule = [&](Core::GpuCompiledGraph& plan){
        return scheduler.scheduleGraph(graph, options, analysis, assignments, plan, recorded, transaction);
    };
    if(!schedule(first))
        return DetachDeviceAndFail(scheduler, *device);
    {
        const Core::GpuCompiledGraph::ReadView view(first);
        if(!view.valid() || schedule(second) || !recorded.validFor(first, view) || !transaction.validFor(view))
            return DetachDeviceAndFail(scheduler, *device);
    }
    if(!schedule(second))
        return DetachDeviceAndFail(scheduler, *device);
    return scheduler.detachDevice(*device);
}

[[nodiscard]] inline b8 VerifyTlasBuildRetainsBlasUntilDiscard(b8& supported){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u, Core::HardwareRayTracingPolicy::Automatic);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    supported = device->queryFeatureSupport(Core::Feature::RayTracingAccelStruct);
    if(!supported)
        return true;

    Core::GpuTaskScheduler gpuScheduler(*device);
    {
        struct TestVertex3{
            f32 x = 0.f;
            f32 y = 0.f;
            f32 z = 0.f;
        };
        Core::BufferDesc vbDesc;
        vbDesc.setByteSize(3u * sizeof(TestVertex3))
            .setIsVertexBuffer(true)
            .setIsAccelStructBuildInput(true)
            .setDebugName(Name("tests/gpu_builtin/rt_tri_vb"));
        Core::BufferDesc instBufDesc;
        instBufDesc.setByteSize(sizeof(Core::RayTracingPackedInstance))
            .setIsAccelStructBuildInput(true)
            .setDebugName(Name("tests/gpu_builtin/rt_tlas_inst_buf"));
        auto vb = device->createBuffer(vbDesc);
        auto instBuf = device->createBuffer(instBufDesc);
        if(!vb || !instBuf)
            return DetachDeviceAndFail(gpuScheduler, *device);

        Core::RayTracingGeometryTriangles triangles;
        triangles.setVertexBuffer(**vb)
            .setVertexFormat(Core::Format::RGB32_FLOAT)
            .setVertexStride(sizeof(TestVertex3))
            .setVertexCount(3u);
        Core::RayTracingGeometryDesc geom;
        geom.setTriangles(triangles).setFlags(Core::RayTracingGeometryFlags::Opaque);

        Core::RayTracingAccelStructDesc blasDesc = device->makeAccelStructDesc();
        blasDesc.addBottomLevelGeometry(geom)
            .setBuildFlags(Core::RayTracingAccelStructBuildFlags::PreferFastBuild)
            .setDebugName(Name("tests/gpu_builtin/blas"));
        Core::RayTracingAccelStructDesc tlasDesc = device->makeAccelStructDesc();
        tlasDesc.setTopLevelMaxInstances(1u)
            .setBuildFlags(Core::RayTracingAccelStructBuildFlags::PreferFastBuild)
            .setDebugName(Name("tests/gpu_builtin/tlas"));

        auto blas = device->createAccelStruct(blasDesc);
        auto tlas = device->createAccelStruct(tlasDesc);
        if(!blas || !tlas)
            return DetachDeviceAndFail(gpuScheduler, *device);

        Core::GpuTaskGraph rtGraph(session.allocator.getObjectArena());
        Core::GpuTaskGraphAnalysis rtAnalysis(session.allocator.getObjectArena());
        Core::GpuTaskGraphQueueAssignments rtAssignments(session.allocator.getObjectArena());
        Core::GpuCompiledGraph rtCompiled(session.allocator.getObjectArena());
        Core::GpuRecordedGraph rtRecorded(session.allocator.getObjectArena());
        Core::GpuGraphSubmissionTransaction rtTransaction(session.allocator.getObjectArena());

        const auto vbRes = rtGraph.importBuffer(
            *vb,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_builtin/rt_vb"))
                .setMarkerLabel(AStringView("RT VB"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::Common)
        );
        const auto instBufRes = rtGraph.importBuffer(
            *instBuf,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_builtin/rt_inst_buf"))
                .setMarkerLabel(AStringView("RT Inst Buf"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::Common)
        );
        const auto blasRes = rtGraph.importAccelStruct(
            *blas,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_builtin/rt_blas"))
                .setMarkerLabel(AStringView("RT BLAS"))
                .setType(Core::GpuGraphResourceType::AccelStruct)
                .setInitialState(Core::ResourceStates::Unknown)
        );
        const auto tlasRes = rtGraph.importAccelStruct(
            *tlas,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_builtin/rt_tlas"))
                .setMarkerLabel(AStringView("RT TLAS"))
                .setType(Core::GpuGraphResourceType::AccelStruct)
                .setInitialState(Core::ResourceStates::Unknown)
        );
        if(!vbRes || !instBufRes || !blasRes || !tlasRes)
            return DetachDeviceAndFail(gpuScheduler, *device);
        {
            const Core::GpuTaskGraph::DeclarationReadView rtDeclView(rtGraph);
            if(rtDeclView.findImportedAccelStruct(*blas) != *blasRes)
                return DetachDeviceAndFail(gpuScheduler, *device);
        }

        Core::RayTracingInstanceDesc instanceDesc;
        instanceDesc.setInstanceID(0u).setInstanceMask(0xFFu).setBottomLevelAS(blas->get());
        const Core::RayTracingPackedInstance packedInst = Core::PackTopLevelAccelStructInstance(instanceDesc, blas->get());

        if(rtGraph.addBuildBlasTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/blas_invalid_tlas")).setMarkerLabel(AStringView("Invalid TLAS as BLAS")),
            Core::GpuBuildBlasTaskDesc()
                .setDestination(*tlasRes)
                .setGeometries(Span<const Core::RayTracingGeometryDesc>(&geom, 1u))
        ))
            return DetachDeviceAndFail(gpuScheduler, *device);
        if(rtGraph.addBuildTlasTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/tlas_invalid_both")).setMarkerLabel(AStringView("Invalid Both TLAS")),
            Core::GpuBuildTlasTaskDesc{
                .destination = *tlasRes,
                .instances = &instanceDesc,
                .instanceBuffer = *instBufRes,
                .instanceCount = 1u,
            }
        ))
            return DetachDeviceAndFail(gpuScheduler, *device);

        const Array<TestVertex3, 3u> triVerts = {{ TestVertex3{ -1.f, -1.f, 0.f }, TestVertex3{ 1.f, -1.f, 0.f }, TestVertex3{ 0.f, 1.f, 0.f } }};
        const auto vbBlob = rtGraph.copyUploadElements<TestVertex3>(Span<const TestVertex3>(triVerts.data(), triVerts.size()));
        const auto instBlob = rtGraph.copyUploadValue(packedInst);
        if(!vbBlob || !instBlob)
            return DetachDeviceAndFail(gpuScheduler, *device);
        if(!rtGraph.addUploadBufferTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rt_upload_vb")).setMarkerLabel(AStringView("Upload RT VB")),
            Core::GpuUploadBufferTaskDesc{
                .source = *vbBlob,
                .destination = *vbRes,
                .destinationOffsetBytes = 0u,
                .finalState = Core::ResourceStates::AccelStructBuildInput,
            }
        ) || !rtGraph.addUploadBufferTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/rt_upload_inst")).setMarkerLabel(AStringView("Upload RT Inst")),
            Core::GpuUploadBufferTaskDesc{
                .source = *instBlob,
                .destination = *instBufRes,
                .destinationOffsetBytes = 0u,
                .finalState = Core::ResourceStates::AccelStructBuildInput,
            }
        ))
            return DetachDeviceAndFail(gpuScheduler, *device);

        Core::QueueSubmissionToken blasToken;
        Core::GpuBuildBlasTaskDesc buildBlasDesc;
        buildBlasDesc.setDestination(*blasRes)
            .setGeometries(Span<const Core::RayTracingGeometryDesc>(&geom, 1u))
            .setBuildFlags(Core::RayTracingAccelStructBuildFlags::PreferFastBuild)
            .publishAcceptedToken(blasToken);
        const auto blasTask = rtGraph.addBuildBlasTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/build_blas")).setMarkerLabel(AStringView("Build BLAS")),
            buildBlasDesc
        );

        Core::QueueSubmissionToken tlasCpuToken;
        Core::GpuBuildTlasTaskDesc buildTlasCpuDesc;
        buildTlasCpuDesc.setDestination(*tlasRes)
            .setInstances(Span<const Core::RayTracingInstanceDesc>(&instanceDesc, 1u))
            .setBuildFlags(Core::RayTracingAccelStructBuildFlags::PreferFastBuild)
            .publishAcceptedToken(tlasCpuToken);
        const auto tlasCpuTask = rtGraph.addBuildTlasTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/build_tlas_cpu")).setMarkerLabel(AStringView("Build TLAS CPU")),
            buildTlasCpuDesc
        );

        Core::QueueSubmissionToken tlasGpuToken;
        Core::GpuBuildTlasTaskDesc buildTlasGpuDesc;
        buildTlasGpuDesc.setDestination(*tlasRes)
            .setInstanceBuffer(*instBufRes, 0u, 1u)
            .setReferencedBlases(Span<const Core::GpuGraphResourceId>(&(*blasRes), 1u))
            .setBuildFlags(Core::RayTracingAccelStructBuildFlags::PreferFastBuild)
            .publishAcceptedToken(tlasGpuToken);
        const auto tlasGpuTask = rtGraph.addBuildTlasTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_builtin/build_tlas_gpu")).setMarkerLabel(AStringView("Build TLAS GPU")),
            buildTlasGpuDesc
        );
        if(!blasTask || !tlasCpuTask || !tlasGpuTask)
            return DetachDeviceAndFail(gpuScheduler, *device);

        if(!gpuScheduler.scheduleGraph(rtGraph, Core::GpuTaskGraphCompileOptions{}, rtAnalysis, rtAssignments, rtCompiled, rtRecorded, rtTransaction))
            return DetachDeviceAndFail(gpuScheduler, *device);
        if(!gpuScheduler.executeGraph(Core::GpuTaskGraphNormalExecutionDesc{}, rtGraph, rtCompiled, rtRecorded, rtTransaction))
            return DetachDeviceAndFail(gpuScheduler, *device);
        if(!gpuScheduler.wait() || !blasToken.valid() || !tlasCpuToken.valid() || !tlasGpuToken.valid())
            return DetachDeviceAndFail(gpuScheduler, *device);

        const auto verifyPendingBuild = [&](const Core::QueueSubmissionToken& token, const b8 expectBlasOwner, const auto& recordBuild){
            const Core::GpuPhysicalQueueId queue{ .index = token.physicalQueueIndex, .deviceGeneration = token.deviceGeneration };
            const auto pendingBuild = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
            if(!pendingBuild)
                return false;
            (*pendingBuild)->open();
            const u32 blasReferences = (*blas)->getReferenceCount();
            const u32 tlasReferences = (*tlas)->getReferenceCount();
            recordBuild(**pendingBuild);
            (*pendingBuild)->close();
            if((*pendingBuild)->commandRecordingFailed() || (*tlas)->getReferenceCount() <= tlasReferences)
                return false;
            if(((*blas)->getReferenceCount() > blasReferences) != expectBlasOwner)
                return false;
            (*pendingBuild)->open();
            (*pendingBuild)->close();
            return (*blas)->getReferenceCount() == blasReferences;
        };
        const auto recordCpuBuild = [&](Core::CommandList& cmd){
            cmd.buildTopLevelAccelStruct(**tlas, instanceDesc, Core::RayTracingAccelStructBuildFlags::PreferFastBuild);
        };
        const auto verifyBufferBuild = [&](const Span<const Core::RayTracingAccelStructHandle> owners){
            return verifyPendingBuild(tlasGpuToken, !owners.empty(), [&](Core::CommandList& cmd){
                cmd.beginTrackingBufferState(**instBuf, Core::ResourceStates::AccelStructBuildInput);
                cmd.buildTopLevelAccelStructFromBuffer(**tlas, **instBuf, 0u, 1u, owners, Core::RayTracingAccelStructBuildFlags::PreferFastBuild);
            });
        };
        if(!verifyPendingBuild(tlasCpuToken, true, recordCpuBuild) || !verifyBufferBuild(Span<const Core::RayTracingAccelStructHandle>(&*blas, 1u)) || !verifyBufferBuild({}))
            return DetachDeviceAndFail(gpuScheduler, *device);
    }

    return gpuScheduler.detachDevice(*device);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

