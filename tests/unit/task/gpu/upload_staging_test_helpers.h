// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <tests/unit/graphics/resource_test_helpers.h>

#include <core/task/gpu/capture/command_ir.h>
#include <core/task/gpu/compiler/compiler.h>
#include <core/task/gpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GpuUploadStagingUnitHelpers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 ExecuteGraphOnDevice(
    Core::GpuTaskScheduler& scheduler,
    Core::GpuTaskGraph& graph,
    Core::GpuTaskGraphAnalysis& analysis,
    Core::GpuTaskGraphQueueAssignments& assignments,
    Core::GpuCompiledGraph& compiled,
    Core::GpuRecordedGraph& recorded,
    Core::GpuGraphSubmissionTransaction& transaction,
    Core::GpuCommandIrCapture* const capture = nullptr
){
    Core::Alloc::ScratchArena scratchArena(Name("tests/gpu_upload_staging/scratch"));
    Core::GpuTaskGraphCompileOptions compileOptions;
    if(!scheduler.scheduleGraph(graph, compileOptions, scratchArena, analysis, assignments, compiled, recorded, transaction))
        return false;

    Core::GpuTaskGraphNormalExecutionDesc execDesc;
    execDesc.commandIrCapture = capture;
    if(!scheduler.executeGraph(execDesc, scratchArena, graph, compiled, recorded, transaction, nullptr))
        return false;

    const u64 recordingAttemptGeneration = recorded.recordingAttemptGeneration();
    if(recordingAttemptGeneration != 0u && !transaction.discardUnaccepted(graph, compiled, recordingAttemptGeneration))
        return false;

    return scheduler.wait();
}

template<typename UploadT>
struct PendingUpload final{
    Name identity;
    AStringView markerLabel;
    UploadT upload;
};

[[nodiscard]] inline b8 VerifySingleCopyAndZeroCopyUploadsForBuffersAndTextures(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr u32 s_WordCount = 256u;
    constexpr usize s_BufferBytes = static_cast<usize>(s_WordCount) * sizeof(u32);
    constexpr u32 s_TexWidth = 8u;
    constexpr u32 s_TexHeight = 8u;
    constexpr usize s_TexRowPitch = static_cast<usize>(s_TexWidth) * 4u;
    constexpr usize s_TexBytes = s_TexRowPitch * static_cast<usize>(s_TexHeight);

    Core::BufferDesc dstBufDesc;
    dstBufDesc.setByteSize(s_BufferBytes).setDebugName(Name("tests/gpu_upload/dst_copy_buf"));
    Core::BufferDesc dstZeroCopyBufDesc;
    dstZeroCopyBufDesc.setByteSize(s_BufferBytes).setDebugName(Name("tests/gpu_upload/dst_zerocopy_buf"));
    Core::BufferDesc dstDevicelessBufDesc;
    dstDevicelessBufDesc.setByteSize(s_BufferBytes).setDebugName(Name("tests/gpu_upload/dst_deviceless_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_BufferBytes).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_upload/rb_buf"));

    Core::TextureDesc dstTexDesc;
    dstTexDesc.setWidth(s_TexWidth).setHeight(s_TexHeight).setFormat(Core::Format::RGBA8_UNORM).setName(Name("tests/gpu_upload/dst_tex"));
    Core::TextureDesc rbTexDesc;
    rbTexDesc.setWidth(s_TexWidth).setHeight(s_TexHeight).setFormat(Core::Format::RGBA8_UNORM).setName(Name("tests/gpu_upload/rb_tex"));

    auto dstCopyBuf = device->createBuffer(dstBufDesc);
    auto dstZeroCopyBuf = device->createBuffer(dstZeroCopyBufDesc);
    auto dstDevicelessBuf = device->createBuffer(dstDevicelessBufDesc);
    auto rbCopyBuf = device->createBuffer(rbDesc);
    auto rbZeroCopyBuf = device->createBuffer(rbDesc);
    auto rbDevicelessBuf = device->createBuffer(rbDesc);
    auto dstTex = device->createTexture(dstTexDesc);
    auto rbStagingTex = device->createStagingTexture(rbTexDesc, Core::CpuAccessMode::Read);
    if(!dstCopyBuf || !dstZeroCopyBuf || !dstDevicelessBuf || !rbCopyBuf || !rbZeroCopyBuf || !rbDevicelessBuf || !dstTex || !rbStagingTex)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!gpuScheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuUploadStagingUnitHelpers: Failed to detach device from scheduler"));
    });

    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    const Core::GpuUploadStagingPoolStatistics statsBefore = device->getGraphUploadStagingStatistics();
    if(!graph.setUploadDevice(*device))
        return false;

    Vector<u32, Core::Alloc::GlobalArena> copyInput(s_WordCount, 0u, session.allocator.getObjectArena());
    for(u32 i = 0u; i < s_WordCount; ++i)
        copyInput[i] = 0x9E370000u ^ (i * 0x01010101u);

    const auto copyBlob = graph.copyUploadElements<u32>(Span<const u32>(copyInput.data(), copyInput.size()));
    const auto zeroAlloc = graph.allocateUploadElements<u32>(s_WordCount);
    const auto texAlloc = graph.allocateUploadData(s_TexBytes, 16u);
    if(!copyBlob || !zeroAlloc || !zeroAlloc->valid() || !texAlloc || !texAlloc->valid())
        return false;

    u32* const zeroDstWords = static_cast<u32*>(zeroAlloc->data);
    for(u32 i = 0u; i < s_WordCount; ++i)
        zeroDstWords[i] = 0x51A70000u + (i * 17u);

    u8* const texDstBytes = static_cast<u8*>(texAlloc->data);
    for(usize idx = 0u; idx < s_TexBytes; ++idx)
        texDstBytes[idx] = static_cast<u8>((idx * 13u + 7u) & 0xFFu);

    {
        const Core::GpuTaskGraph::DeclarationReadView decls(graph);
        const Core::GpuUploadStagingSlice* const copySlice = decls.uploadBlobStagingSlice(*copyBlob);
        const Core::GpuUploadStagingSlice* const zeroSlice = decls.uploadBlobStagingSlice(zeroAlloc->blob);
        const Core::GpuUploadStagingSlice* const texSlice = decls.uploadBlobStagingSlice(texAlloc->blob);
        const auto zeroDataView = decls.uploadBlobData(zeroAlloc->blob);
        if(!copySlice || !copySlice->valid() || !zeroSlice || !zeroSlice->valid() || !texSlice || !texSlice->valid())
            return false;
        if(!zeroDataView || zeroDataView->data() != zeroSlice->cpuAddress || zeroDataView->size() != s_BufferBytes)
            return false;
    }

    const Core::GpuUploadStagingPoolStatistics statsAfter = device->getGraphUploadStagingStatistics();
    if(statsAfter.totalSliceCount < statsBefore.totalSliceCount + 3u)
        return false;

    const auto copyBufRes = graph.importBuffer(
        *dstCopyBuf,
        Core::GpuGraphResourceDesc().setIdentity(Name("tests/gpu_upload/copy_res")).setMarkerLabel(AStringView("Copy Res")).setType(Core::GpuGraphResourceType::Buffer).setInitialState(Core::ResourceStates::Common)
    );
    const auto zeroBufRes = graph.importBuffer(
        *dstZeroCopyBuf,
        Core::GpuGraphResourceDesc().setIdentity(Name("tests/gpu_upload/zero_res")).setMarkerLabel(AStringView("Zero Res")).setType(Core::GpuGraphResourceType::Buffer).setInitialState(Core::ResourceStates::Common)
    );
    const auto texRes = graph.importTexture(
        *dstTex,
        Core::GpuGraphResourceDesc().setIdentity(Name("tests/gpu_upload/tex_res")).setMarkerLabel(AStringView("Tex Res")).setType(Core::GpuGraphResourceType::Texture).setInitialState(Core::ResourceStates::Common)
    );
    if(!copyBufRes || !zeroBufRes || !texRes)
        return false;

    const auto uploadCopyTask = graph.addUploadBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/up_copy")).setMarkerLabel(AStringView("Up Copy")),
        Core::GpuUploadBufferTaskDesc{ .source = *copyBlob, .destination = *copyBufRes, .finalState = Core::ResourceStates::CopySource }
    );
    if(!uploadCopyTask)
        return false;

    const PendingUpload<Core::GpuUploadBufferTaskDesc> zero{
        Name("tests/gpu_upload/up_zero"), AStringView("Up Zero"),
        { .source = zeroAlloc->blob, .destination = *zeroBufRes, .finalState = Core::ResourceStates::CopySource }
    };
    const PendingUpload<Core::GpuUploadTextureTaskDesc> texture{
        Name("tests/gpu_upload/up_tex"), AStringView("Up Tex"),
        { .source = texAlloc->blob, .destination = *texRes, .rowPitch = s_TexRowPitch, .finalState = Core::ResourceStates::CopySource }
    };
    const Span<const PendingUpload<Core::GpuUploadBufferTaskDesc>> buffers(&zero, 1u);
    const Span<const PendingUpload<Core::GpuUploadTextureTaskDesc>> textures(&texture, 1u);
    const u64 revision = Core::GpuTaskGraph::DeclarationReadView(graph).declarationRevision();
    struct UploadBarrier final{
        [[nodiscard]] Core::GpuTaskCommandRequirements commandRequirements()const noexcept{
            return { .requiredCapabilities = Core::GpuQueueCapability::Transfer };
        }

        [[nodiscard]] b8 record(Core::CommandList&, const Core::GpuTaskRecordContext&)const noexcept{
            return true;
        }
    };
    Core::GpuTaskDesc consumer;
    consumer.setDependency(*uploadCopyTask);
    if(graph.addPayloadTaskWithUploads(consumer, UploadBarrier{}, buffers, textures))
        return false;
    {
        const Core::GpuTaskGraph::DeclarationReadView declarations(graph);
        if(declarations.taskCount() != 1u || declarations.declarationRevision() != revision)
            return false;
    }
    consumer.setIdentity(Name("tests/gpu_upload/consumer")).setMarkerLabel(AStringView("Upload consumer"));
    const auto uploads = graph.addPayloadTaskWithUploads(consumer, UploadBarrier{}, buffers, textures);
    if(!uploads)
        return false;

    if(
        !graph.addReadbackBufferTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/rb_copy")).setMarkerLabel(AStringView("RB Copy")).setDependencies(Span<const Core::GpuTaskId>(&*uploadCopyTask, 1u)),
            Core::GpuReadbackBufferTaskDesc().setSource(*copyBufRes).setStagingBuffer(*rbCopyBuf).setDataSizeBytes(s_BufferBytes)
        )
        || !graph.addReadbackBufferTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/rb_zero")).setMarkerLabel(AStringView("RB Zero")).setDependencies(Span<const Core::GpuTaskId>(&*uploads, 1u)),
            Core::GpuReadbackBufferTaskDesc().setSource(*zeroBufRes).setStagingBuffer(*rbZeroCopyBuf).setDataSizeBytes(s_BufferBytes)
        )
        || !graph.addReadbackTextureTask(
            Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/rb_tex")).setMarkerLabel(AStringView("RB Tex")).setDependencies(Span<const Core::GpuTaskId>(&*uploads, 1u)),
            Core::GpuReadbackTextureTaskDesc().setSource(*texRes).setStagingTexture(*rbStagingTex)
        )
    )
        return false;

    if(!ExecuteGraphOnDevice(gpuScheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    Vector<u32, Core::Alloc::GlobalArena> readbackCopy(s_WordCount, 0u, session.allocator.getObjectArena());
    Vector<u32, Core::Alloc::GlobalArena> readbackZero(s_WordCount, 0u, session.allocator.getObjectArena());
    if(!device->readMappedBuffer(**rbCopyBuf, readbackCopy) || !device->readMappedBuffer(**rbZeroCopyBuf, readbackZero))
        return false;
    for(u32 i = 0u; i < s_WordCount; ++i){
        if(readbackCopy[i] != copyInput[i] || readbackZero[i] != (0x51A70000u + (i * 17u)))
            return false;
    }

    const auto mappedTex = device->mapStagingTexture(**rbStagingTex, Core::TextureSlice(), Core::CpuAccessMode::Read);
    if(!mappedTex || !mappedTex->data)
        return false;
    const u8* const mappedPtr = static_cast<const u8*>(mappedTex->data);
    for(u32 y = 0u; y < s_TexHeight; ++y){
        const u8* const rowPtr = mappedPtr + static_cast<usize>(y) * mappedTex->rowPitch;
        for(usize xByte = 0u; xByte < s_TexRowPitch; ++xByte){
            const usize linearIdx = static_cast<usize>(y) * s_TexRowPitch + xByte;
            if(rowPtr[xByte] != static_cast<u8>((linearIdx * 13u + 7u) & 0xFFu)){
                device->unmapStagingTexture(**rbStagingTex);
                return false;
            }
        }
    }
    device->unmapStagingTexture(**rbStagingTex);

    transaction.reset(compiled);
    recorded.reset(compiled);
    graph.reset();
    analysis.reset();
    assignments.reset();
    compiled.reset();

    const auto devicelessAlloc = graph.allocateUploadElements<u32>(s_WordCount);
    if(!devicelessAlloc || !devicelessAlloc->valid())
        return false;
    {
        const Core::GpuTaskGraph::DeclarationReadView decls(graph);
        if(decls.uploadBlobStagingSlice(devicelessAlloc->blob) != nullptr)
            return false;
    }
    u32* const devicelessWords = static_cast<u32*>(devicelessAlloc->data);
    for(u32 i = 0u; i < s_WordCount; ++i)
        devicelessWords[i] = 0xCAFE0000u ^ i;

    const auto devicelessRes = graph.importBuffer(
        *dstDevicelessBuf,
        Core::GpuGraphResourceDesc().setIdentity(Name("tests/gpu_upload/deviceless_res")).setMarkerLabel(AStringView("Deviceless Res")).setType(Core::GpuGraphResourceType::Buffer).setInitialState(Core::ResourceStates::Common)
    );
    if(!devicelessRes)
        return false;
    const auto devicelessUpload = graph.addUploadBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/up_deviceless")).setMarkerLabel(AStringView("Up Deviceless")),
        Core::GpuUploadBufferTaskDesc{ .source = devicelessAlloc->blob, .destination = *devicelessRes, .finalState = Core::ResourceStates::CopySource }
    );
    if(!devicelessUpload)
        return false;
    if(!graph.addReadbackBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_upload/rb_deviceless")).setMarkerLabel(AStringView("RB Deviceless")).setDependencies(Span<const Core::GpuTaskId>(&*devicelessUpload, 1u)),
        Core::GpuReadbackBufferTaskDesc().setSource(*devicelessRes).setStagingBuffer(*rbDevicelessBuf).setDataSizeBytes(s_BufferBytes)
    ))
        return false;

    if(!ExecuteGraphOnDevice(gpuScheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    Vector<u32, Core::Alloc::GlobalArena> readbackDeviceless(s_WordCount, 0u, session.allocator.getObjectArena());
    if(!device->readMappedBuffer(**rbDevicelessBuf, readbackDeviceless))
        return false;
    for(u32 i = 0u; i < s_WordCount; ++i){
        if(readbackDeviceless[i] != (0xCAFE0000u ^ i))
            return false;
    }

    transaction.reset(compiled);
    recorded.reset(compiled);
    graph.reset();
    return true;
}

[[nodiscard]] inline b8 VerifyTimelineGuardedStagingChunkRecyclingAndGeneration(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr usize s_ThreeMib = 3u * 1024u * 1024u;
    Core::BufferDesc dstDesc;
    dstDesc.setByteSize(s_ThreeMib).setDebugName(Name("tests/gpu_upload/recycle_dst"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_upload/recycle_rb"));
    auto dstBuf1 = device->createBuffer(dstDesc);
    auto rbBuf1 = device->createBuffer(rbDesc);
    if(!dstBuf1 || !rbBuf1)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!gpuScheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuUploadStagingUnitHelpers: Failed to detach device from scheduler"));
    });

    {
        Core::GpuTaskGraph graphA(session.allocator.getObjectArena());
        Core::GpuTaskGraph graphB(session.allocator.getObjectArena());
        if(!graphA.setUploadDevice(*device) || !graphB.setUploadDevice(*device))
            return false;

        const auto allocA = graphA.allocateUploadData(s_ThreeMib, 256u);
        if(!allocA || !allocA->valid())
            return false;
        if(graphA.setUploadDevice(nullptr))
            return false;
        {
            const Core::GpuTaskGraph::DeclarationReadView declCheckA(graphA);
            if(declCheckA.validForDeviceGeneration(static_cast<u16>(device->getDeviceGeneration() + 1u)))
                return false;
        }

        const auto statsAfterA = device->getGraphUploadStagingStatistics();
        const auto allocB = graphB.allocateUploadData(s_ThreeMib, 256u);
        if(!allocB || !allocB->valid())
            return false;
        const auto statsAfterB = device->getGraphUploadStagingStatistics();
        if(statsAfterB.totalChunkCount < statsAfterA.totalChunkCount + 1u)
            return false;

        const Core::Buffer* bufA = nullptr;
        const Core::Buffer* bufB = nullptr;
        {
            const Core::GpuTaskGraph::DeclarationReadView declA(graphA);
            const Core::GpuTaskGraph::DeclarationReadView declB(graphB);
            bufA = declA.uploadBlobStagingSlice(allocA->blob)->buffer;
            bufB = declB.uploadBlobStagingSlice(allocB->blob)->buffer;
        }
        if(!bufA || !bufB || bufA == bufB)
            return false;

        graphA.reset();
        if(!graphA.setUploadDevice(*device))
            return false;

        const u64 recyclesBeforeAbandonedReuse = device->getGraphUploadStagingStatistics().recycledChunkCount;
        const auto allocC = graphA.allocateUploadData(s_ThreeMib, 256u);
        if(!allocC || !allocC->valid())
            return false;
        const auto statsAfterC = device->getGraphUploadStagingStatistics();
        if(statsAfterC.recycledChunkCount <= recyclesBeforeAbandonedReuse || statsAfterC.totalChunkCount != statsAfterB.totalChunkCount)
            return false;
    }

    const auto hostSignal = device->allocateHostSignal();
    if(!hostSignal || !hostSignal->valid())
        return false;
    b8 hostSignalFired = false;
    ScopeExit ensureHostSignalFired([&]()noexcept{
        if(!hostSignalFired && !device->signalHostSignal(*hostSignal))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuUploadStagingUnitHelpers: Failed to signal host signal on exit"));
    });

    Core::QueueSubmissionToken uploadToken1;
    const Core::Buffer* submittedChunkBuffer = nullptr;
    u64 chunkCountBeforeSubmit = 0u;
    {
        Core::GpuTaskGraph graph1(session.allocator.getObjectArena());
        Core::GpuTaskGraphAnalysis analysis1(session.allocator.getObjectArena());
        Core::GpuTaskGraphQueueAssignments assignments1(session.allocator.getObjectArena());
        Core::GpuCompiledGraph compiled1(session.allocator.getObjectArena());
        Core::GpuRecordedGraph recorded1(session.allocator.getObjectArena());
        Core::GpuGraphSubmissionTransaction transaction1(session.allocator.getObjectArena());

        if(!graph1.setUploadDevice(*device))
            return false;
        const auto extSig = graph1.importHostSignalCompletion(Name("tests/gpu_upload/gate"), AStringView("Host Gate"), *hostSignal);
        const auto buf1Res = graph1.importBuffer(
            *dstBuf1,
            Core::GpuGraphResourceDesc().setIdentity(Name("tests/gpu_upload/gate_buf")).setMarkerLabel(AStringView("Gate Buf")).setType(Core::GpuGraphResourceType::Buffer).setInitialState(Core::ResourceStates::Common)
        );
        const auto alloc1 = graph1.allocateUploadData(s_ThreeMib, 256u);
        if(!extSig || !buf1Res || !alloc1 || !alloc1->valid())
            return false;

        u32* const words1 = static_cast<u32*>(alloc1->data);
        for(u32 i = 0u; i < 16u; ++i)
            words1[i] = 0xDEADBEEFu ^ i;
        {
            const Core::GpuTaskGraph::DeclarationReadView decl1(graph1);
            submittedChunkBuffer = decl1.uploadBlobStagingSlice(alloc1->blob)->buffer;
        }
        if(!submittedChunkBuffer)
            return false;

        Core::GpuUploadBufferTaskDesc gatedUploadDesc;
        gatedUploadDesc.source = alloc1->blob;
        gatedUploadDesc.destination = *buf1Res;
        gatedUploadDesc.finalState = Core::ResourceStates::CopySource;
        gatedUploadDesc.publishAcceptedToken(uploadToken1);

        const auto upTask1 = graph1.addUploadBufferTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_upload/gated_up"))
                .setMarkerLabel(AStringView("Gated Up"))
                .setExternalDependencies(Span<const Core::GpuExternalCompletionId>(&*extSig, 1u)),
            gatedUploadDesc
        );
        if(!upTask1)
            return false;

        Core::Alloc::ScratchArena scratch1(Name("tests/gpu_upload_staging/scratch1"));
        if(!gpuScheduler.scheduleGraph(graph1, Core::GpuTaskGraphCompileOptions{}, scratch1, analysis1, assignments1, compiled1, recorded1, transaction1))
            return false;
        if(!gpuScheduler.executeGraph(Core::GpuTaskGraphNormalExecutionDesc{}, scratch1, graph1, compiled1, recorded1, transaction1, nullptr))
            return false;
        const u64 attemptGen = recorded1.recordingAttemptGeneration();
        if(attemptGen != 0u && !transaction1.discardUnaccepted(graph1, compiled1, attemptGen))
            return false;
        if(!uploadToken1.valid())
            return false;

        chunkCountBeforeSubmit = device->getGraphUploadStagingStatistics().totalChunkCount;

        transaction1.reset(compiled1);
        recorded1.reset(compiled1);
        graph1.reset();
    }

    Core::GpuTaskGraph graphHold(session.allocator.getObjectArena());
    if(!graphHold.setUploadDevice(*device))
        return false;
    const auto allocHold = graphHold.allocateUploadData(s_ThreeMib, 256u);
    if(!allocHold || !allocHold->valid())
        return false;
    const Core::Buffer* holdChunkBuffer = nullptr;
    {
        const Core::GpuTaskGraph::DeclarationReadView declHold(graphHold);
        holdChunkBuffer = declHold.uploadBlobStagingSlice(allocHold->blob)->buffer;
    }
    if(!holdChunkBuffer || holdChunkBuffer == submittedChunkBuffer)
        return false;
    if(device->getGraphUploadStagingStatistics().totalChunkCount < chunkCountBeforeSubmit)
        return false;

    if(!device->signalHostSignal(*hostSignal))
        return false;
    hostSignalFired = true;
    if(!device->waitForSubmissionToken(uploadToken1))
        return false;
    if(!gpuScheduler.wait())
        return false;

    const Core::GpuUploadStagingPoolStatistics statsBeforeRecycleAfterSignal = device->getGraphUploadStagingStatistics();
    Core::GpuTaskGraph graphRecycle(session.allocator.getObjectArena());
    if(!graphRecycle.setUploadDevice(*device))
        return false;
    const auto allocRecycle = graphRecycle.allocateUploadData(s_ThreeMib, 256u);
    if(!allocRecycle || !allocRecycle->valid())
        return false;
    const Core::Buffer* recycledChunkBuffer = nullptr;
    {
        const Core::GpuTaskGraph::DeclarationReadView declRecycle(graphRecycle);
        recycledChunkBuffer = declRecycle.uploadBlobStagingSlice(allocRecycle->blob)->buffer;
    }
    const Core::GpuUploadStagingPoolStatistics statsAfterRecycle = device->getGraphUploadStagingStatistics();
    if(recycledChunkBuffer != submittedChunkBuffer || statsAfterRecycle.recycledChunkCount <= statsBeforeRecycleAfterSignal.recycledChunkCount)
        return false;

    const Core::GpuPhysicalQueueId gfxQueue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    const auto verifyCmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(gfxQueue));
    if(!verifyCmd)
        return false;
    (*verifyCmd)->open();
    (*verifyCmd)->copyBuffer(**rbBuf1, **dstBuf1, 0u, 0u, 64u);
    (*verifyCmd)->close();
    Core::CommandList* const verifyPtr = verifyCmd->get();
    if(!device->executeCommandLists(&verifyPtr, 1u, gfxQueue, Core::QueueSubmissionDesc{}) || !device->waitForIdle())
        return false;

    Array<u32, 16u> rbWords{};
    if(!device->readMappedBuffer(**rbBuf1, rbWords))
        return false;
    for(u32 i = 0u; i < 16u; ++i){
        if(rbWords[i] != (0xDEADBEEFu ^ i))
            return false;
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

