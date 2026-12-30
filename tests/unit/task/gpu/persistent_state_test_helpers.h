// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <tests/unit/graphics/resource_test_helpers.h>

#include <core/task/gpu/compiler/compiler.h>
#include <core/task/gpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GpuPersistentStateUnitHelpers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct FailRecordPayload final{
    Core::GpuGraphResourceId resource;

    [[nodiscard]] Core::GpuTaskCommandRequirements commandRequirements()const noexcept{
        return Core::GpuTaskCommandRequirements{ .requiredCapabilities = Core::GpuQueueCapability::Transfer };
    }

    [[nodiscard]] b8 record(Core::CommandList& commandList, const Core::GpuTaskRecordContext& context)const noexcept{
        (void)commandList;
        (void)context;
        return false;
    }
};

struct ClearBufferQueuePayload final{
    Core::GpuGraphResourceId destination;
    u32 clearValue = 0u;
    Core::GpuQueueCapability::Mask requiredCapabilities = Core::GpuQueueCapability::Graphics;
    b8 requiresPrimaryGraphicsQueue = false;
    Core::GpuPhysicalQueueId externalQueue;

    [[nodiscard]] Core::GpuTaskCommandRequirements commandRequirements()const noexcept{
        return Core::GpuTaskCommandRequirements{
            .requiredCapabilities = requiredCapabilities,
            .requiresPrimaryGraphicsQueue = requiresPrimaryGraphicsQueue,
            .externalQueue = externalQueue,
        };
    }

    [[nodiscard]] b8 record(Core::CommandList& commandList, const Core::GpuTaskRecordContext& context)const noexcept{
        Core::Buffer* const dst = context.declarations.bufferForResource(destination);
        if(!dst)
            return false;
        commandList.clearBufferUInt(*dst, clearValue);
        return true;
    }
};

struct CopyBufferQueuePayload final{
    Core::GpuGraphResourceId destination;
    Core::GpuGraphResourceId source;
    u64 dataSizeBytes = 0u;
    Core::GpuQueueCapability::Mask requiredCapabilities = Core::GpuQueueCapability::Graphics;
    b8 requiresPrimaryGraphicsQueue = false;
    Core::GpuPhysicalQueueId externalQueue;

    [[nodiscard]] Core::GpuTaskCommandRequirements commandRequirements()const noexcept{
        return Core::GpuTaskCommandRequirements{
            .requiredCapabilities = requiredCapabilities,
            .requiresPrimaryGraphicsQueue = requiresPrimaryGraphicsQueue,
            .externalQueue = externalQueue,
        };
    }

    [[nodiscard]] b8 record(Core::CommandList& commandList, const Core::GpuTaskRecordContext& context)const noexcept{
        Core::Buffer* const dst = context.declarations.bufferForResource(destination);
        Core::Buffer* const src = context.declarations.bufferForResource(source);
        if(!dst || !src)
            return false;
        commandList.copyBuffer(*dst, *src, 0u, 0u, dataSizeBytes);
        return true;
    }
};

struct GraphStateResetScope final : NoCopy{
    Core::GpuTaskGraph& graph;
    Core::GpuTaskGraphAnalysis& analysis;
    Core::GpuTaskGraphQueueAssignments& assignments;
    Core::GpuCompiledGraph& compiled;
    Core::GpuRecordedGraph& recorded;
    Core::GpuGraphSubmissionTransaction& transaction;


    GraphStateResetScope(
        Core::GpuTaskGraph& graphIn,
        Core::GpuTaskGraphAnalysis& analysisIn,
        Core::GpuTaskGraphQueueAssignments& assignmentsIn,
        Core::GpuCompiledGraph& compiledIn,
        Core::GpuRecordedGraph& recordedIn,
        Core::GpuGraphSubmissionTransaction& transactionIn
    )noexcept
        : graph(graphIn)
        , analysis(analysisIn)
        , assignments(assignmentsIn)
        , compiled(compiledIn)
        , recorded(recordedIn)
        , transaction(transactionIn)
    {}

    void resetAll(){
        transaction.reset(compiled);
        recorded.reset(compiled);
        compiled.reset();
        assignments.reset();
        analysis.reset();
        graph.reset();
    }
};

[[nodiscard]] inline b8 ScheduleAndExecuteFrame(
    Core::GpuTaskScheduler& scheduler,
    Core::GpuTaskGraph& graph,
    Core::GpuTaskGraphAnalysis& analysis,
    Core::GpuTaskGraphQueueAssignments& assignments,
    Core::GpuCompiledGraph& compiled,
    Core::GpuRecordedGraph& recorded,
    Core::GpuGraphSubmissionTransaction& transaction
){
    Core::Alloc::ScratchArena scratchArena(Name("tests/gpu_persistent_state/scratch"));
    if(!scheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, scratchArena, analysis, assignments, compiled, recorded, transaction))
        return false;

    const b8 executed = scheduler.executeGraph(Core::GpuTaskGraphNormalExecutionDesc{}, scratchArena, graph, compiled, recorded, transaction, nullptr);
    const u64 recordingAttemptGeneration = recorded.recordingAttemptGeneration();
    if(recordingAttemptGeneration != 0u && !transaction.discardUnaccepted(graph, compiled, recordingAttemptGeneration))
        return false;
    if(!executed)
        return false;

    return scheduler.wait();
}

[[nodiscard]] inline b8 WriteBufferPatternFrame(
    Core::GpuTaskScheduler& scheduler,
    Core::GraphicsArena& arena,
    Core::BufferHandle& buffer,
    const u32 pattern,
    const Core::ResourceQueueSharing::Mask queueSharing,
    const Core::GpuQueueCapability::Mask capabilities,
    const b8 requiresPrimaryGraphicsQueue,
    const Core::GpuPhysicalQueueId externalQueue = {}
){
    Core::GpuTaskGraph graph(arena);
    Core::GpuTaskGraphAnalysis analysis(arena);
    Core::GpuTaskGraphQueueAssignments assignments(arena);
    Core::GpuCompiledGraph compiled(arena);
    Core::GpuRecordedGraph recorded(arena);
    Core::GpuGraphSubmissionTransaction transaction(arena);

    const auto bufRes = graph.importBuffer(
        buffer,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/write_buf"))
            .setMarkerLabel(AStringView("Persistent Write Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setQueueSharing(queueSharing)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!bufRes)
        return false;

    Core::GpuTaskSchedulingHint scheduling;
    scheduling.allowSameClassQueueRouting = !requiresPrimaryGraphicsQueue;
    scheduling.preferNonPrimarySameClassQueue = !requiresPrimaryGraphicsQueue;
    const Core::GpuTaskResourceUse writeUse{
        .resource = *bufRes,
        .range = {},
        .requiredState = Core::ResourceStates::CopyDest,
        .access = Core::GpuTaskResourceAccess::Write,
    };
    const auto task = graph.addPayloadTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_persistent_state/write_task"))
            .setMarkerLabel(AStringView("Persistent Write Task"))
            .setScheduling(scheduling)
            .setResourceUses(Span<const Core::GpuTaskResourceUse>(&writeUse, 1u)),
        ClearBufferQueuePayload{
            .destination = *bufRes,
            .clearValue = pattern,
            .requiredCapabilities = capabilities,
            .requiresPrimaryGraphicsQueue = requiresPrimaryGraphicsQueue,
            .externalQueue = externalQueue,
        });
    if(!task)
        return false;

    return ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction);
}

[[nodiscard]] inline b8 ReadBufferPatternFrame(
    Core::GraphicsBackend::Device& device,
    Core::GpuTaskScheduler& scheduler,
    Core::GraphicsArena& arena,
    Core::BufferHandle& buffer,
    Core::BufferHandle& readbackBuffer,
    const u64 dataSizeBytes,
    const Core::ResourceQueueSharing::Mask queueSharing,
    const Core::GpuQueueCapability::Mask capabilities,
    const b8 requiresPrimaryGraphicsQueue,
    const u32 expectedPattern,
    const Core::GpuPhysicalQueueId expectedIncompatibleQueue = {}
){
    Core::GpuTaskGraph graph(arena);
    Core::GpuTaskGraphAnalysis analysis(arena);
    Core::GpuTaskGraphQueueAssignments assignments(arena);
    Core::GpuCompiledGraph compiled(arena);
    Core::GpuRecordedGraph recorded(arena);
    Core::GpuGraphSubmissionTransaction transaction(arena);

    const auto bufRes = graph.importBuffer(
        buffer,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/read_buf"))
            .setMarkerLabel(AStringView("Persistent Read Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setQueueSharing(queueSharing)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    const auto rbRes = graph.importBuffer(
        readbackBuffer,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/readback_buf"))
            .setMarkerLabel(AStringView("Persistent Readback Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setQueueSharing(queueSharing)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!bufRes || !rbRes)
        return false;

    Core::GpuTaskSchedulingHint scheduling;
    scheduling.allowSameClassQueueRouting = !requiresPrimaryGraphicsQueue;
    scheduling.preferNonPrimarySameClassQueue = !requiresPrimaryGraphicsQueue;
    const Core::GpuTaskResourceUse uses[2u]{
        {
            .resource = *bufRes,
            .range = {},
            .requiredState = Core::ResourceStates::CopySource,
            .access = Core::GpuTaskResourceAccess::Read,
        },
        {
            .resource = *rbRes,
            .range = {},
            .requiredState = Core::ResourceStates::CopyDest,
            .access = Core::GpuTaskResourceAccess::Write,
        },
    };
    const auto task = graph.addPayloadTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_persistent_state/read_task"))
            .setMarkerLabel(AStringView("Persistent Read Task"))
            .setScheduling(scheduling)
            .setResourceUses(Span<const Core::GpuTaskResourceUse>(uses, 2u)),
        CopyBufferQueuePayload{
            .destination = *rbRes,
            .source = *bufRes,
            .dataSizeBytes = dataSizeBytes,
            .requiredCapabilities = capabilities,
            .requiresPrimaryGraphicsQueue = requiresPrimaryGraphicsQueue,
            .externalQueue = expectedIncompatibleQueue,
        });
    if(!task)
        return false;

    if(expectedIncompatibleQueue.valid()){
        if(scheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction))
            return false;
        const auto& diagnostic = assignments.diagnostic();
        return diagnostic.status == Core::GpuTaskGraphQueueAssignmentStatus::NoCompatibleQueue && diagnostic.task == *task;
    }
    if(!ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    Vector<u32, Core::Alloc::GlobalArena> words(static_cast<usize>(dataSizeBytes / sizeof(u32)), 0u, arena);
    if(!device.readMappedBuffer(*readbackBuffer, words, 0u))
        return false;
    for(const u32 word : words){
        if(word != expectedPattern)
            return false;
    }
    return true;
}

[[nodiscard]] inline b8 VerifyAutomaticCrossFramePersistentStateForTexturesBuffersAndByteRanges(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr usize s_HalfWords = 16u;
    constexpr usize s_HalfBytes = s_HalfWords * sizeof(u32);
    constexpr usize s_TotalWords = 32u;
    constexpr usize s_TotalBytes = s_TotalWords * sizeof(u32);
    constexpr u32 s_Mip0Width = 8u;
    constexpr u32 s_Mip0Height = 8u;
    constexpr u32 s_Mip1Width = 4u;
    constexpr u32 s_Mip1Height = 4u;

    Core::BufferDesc bufDesc;
    bufDesc.setByteSize(s_TotalBytes).setDebugName(Name("tests/gpu_persistent_state/range_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_TotalBytes).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_persistent_state/range_rb"));

    Core::TextureDesc texDesc;
    texDesc.setWidth(s_Mip0Width).setHeight(s_Mip0Height).setMipLevels(2u).setFormat(Core::Format::RGBA8_UNORM).setName(Name("tests/gpu_persistent_state/multi_mip_tex"));
    Core::TextureDesc rbMip0Desc;
    rbMip0Desc.setWidth(s_Mip0Width).setHeight(s_Mip0Height).setFormat(Core::Format::RGBA8_UNORM).setName(Name("tests/gpu_persistent_state/rb_mip0"));
    Core::TextureDesc rbMip1Desc;
    rbMip1Desc.setWidth(s_Mip1Width).setHeight(s_Mip1Height).setFormat(Core::Format::RGBA8_UNORM).setName(Name("tests/gpu_persistent_state/rb_mip1"));

    auto gpuBuf = device->createBuffer(bufDesc);
    auto rbBuf = device->createBuffer(rbDesc);
    auto gpuTex = device->createTexture(texDesc);
    auto rbMip0Tex = device->createStagingTexture(rbMip0Desc, Core::CpuAccessMode::Read);
    auto rbMip1Tex = device->createStagingTexture(rbMip1Desc, Core::CpuAccessMode::Read);
    if(!gpuBuf || !rbBuf || !gpuTex || !rbMip0Tex || !rbMip1Tex)
        return false;

    Core::GraphicsArena& arena = session.allocator.getObjectArena();
    Core::GpuTaskScheduler scheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!scheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuPersistentStateUnitHelpers: Failed to detach device from scheduler"));
    });

    Core::GpuTaskGraph graph(arena);
    Core::GpuTaskGraphAnalysis analysis(arena);
    Core::GpuTaskGraphQueueAssignments assignments(arena);
    Core::GpuCompiledGraph compiled(arena);
    Core::GpuRecordedGraph recorded(arena);
    Core::GpuGraphSubmissionTransaction transaction(arena);
    GraphStateResetScope resetScope(graph, analysis, assignments, compiled, recorded, transaction);

    Array<u32, s_HalfWords> firstHalfWords{};
    Array<u32, s_HalfWords> secondHalfWords{};
    for(usize idx = 0u; idx < s_HalfWords; ++idx){
        firstHalfWords[idx] = 0xA1A10000u + static_cast<u32>(idx);
        secondHalfWords[idx] = 0xB2B20000u + static_cast<u32>(idx);
    }

    if(!graph.setUploadDevice(*device))
        return false;
    const auto firstBlob = graph.copyUploadElements<u32>(Span<const u32>(firstHalfWords.data(), firstHalfWords.size()));
    const auto bufResFrame0 = graph.importBuffer(
        *gpuBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/buf_f0"))
            .setMarkerLabel(AStringView("Persistent Buf F0"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    const auto texResFrame0 = graph.importTexture(
        *gpuTex,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/tex_f0"))
            .setMarkerLabel(AStringView("Persistent Tex F0"))
            .setType(Core::GpuGraphResourceType::Texture)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!firstBlob || !bufResFrame0 || !texResFrame0)
        return false;

    if(!graph.addUploadBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/up_buf_lo")).setMarkerLabel(AStringView("Upload Lo")),
        Core::GpuUploadBufferTaskDesc{ .source = *firstBlob, .destination = *bufResFrame0, .destinationOffsetBytes = 0u, .finalState = Core::ResourceStates::CopyDest }
    ))
        return false;

    Core::GpuClearTextureTaskDesc clearMip0;
    clearMip0.destination = *texResFrame0;
    clearMip0.subresources = Core::TextureSubresourceSet{ 0u, 1u, 0u, 1u };
    clearMip0.valueType = Core::GpuClearTextureTaskValueType::Float;
    clearMip0.floatValue = Core::Color(1.f, 0.f, 0.f, 1.f);
    if(!graph.addClearTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/clear_mip0")).setMarkerLabel(AStringView("Clear Mip0")),
        clearMip0
    ))
        return false;

    Core::GpuClearTextureTaskDesc clearMip1;
    clearMip1.destination = *texResFrame0;
    clearMip1.subresources = Core::TextureSubresourceSet{ 1u, 1u, 0u, 1u };
    clearMip1.valueType = Core::GpuClearTextureTaskValueType::Float;
    clearMip1.floatValue = Core::Color(0.f, 1.f, 0.f, 1.f);
    if(!graph.addClearTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/clear_mip1")).setMarkerLabel(AStringView("Clear Mip1")),
        clearMip1
    ))
        return false;

    if(!ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    resetScope.resetAll();

    if(!graph.setUploadDevice(*device))
        return false;
    const auto secondBlob = graph.copyUploadElements<u32>(Span<const u32>(secondHalfWords.data(), secondHalfWords.size()));
    const auto bufResFrame1 = graph.importBuffer(
        *gpuBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/buf_f1"))
            .setMarkerLabel(AStringView("Persistent Buf F1"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!secondBlob || !bufResFrame1)
        return false;

    if(!graph.addUploadBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/up_buf_hi")).setMarkerLabel(AStringView("Upload Hi")),
        Core::GpuUploadBufferTaskDesc{ .source = *secondBlob, .destination = *bufResFrame1, .destinationOffsetBytes = s_HalfBytes, .finalState = Core::ResourceStates::ShaderResource }
    ))
        return false;

    if(!ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    resetScope.resetAll();

    const auto bufResFrame2 = graph.importBuffer(
        *gpuBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/buf_f2"))
            .setMarkerLabel(AStringView("Persistent Buf F2"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    const auto texResFrame2 = graph.importTexture(
        *gpuTex,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_persistent_state/tex_f2"))
            .setMarkerLabel(AStringView("Persistent Tex F2"))
            .setType(Core::GpuGraphResourceType::Texture)
            .setInitialState(Core::ResourceStates::Unknown)
    );
    if(!bufResFrame2 || !texResFrame2)
        return false;

    if(!graph.addReadbackBufferTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/rb_buf_f2")).setMarkerLabel(AStringView("Readback Buf F2")),
        Core::GpuReadbackBufferTaskDesc()
            .setSource(*bufResFrame2)
            .setSourceOffsetBytes(0u)
            .setStagingBuffer(*rbBuf)
            .setDestinationOffsetBytes(0u)
            .setDataSizeBytes(s_TotalBytes)
    ))
        return false;

    if(!graph.addReadbackTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/rb_mip0_f2")).setMarkerLabel(AStringView("Readback Mip0 F2")),
        Core::GpuReadbackTextureTaskDesc()
            .setSource(*texResFrame2)
            .setSourceSlice(Core::TextureSlice())
            .setStagingTexture(*rbMip0Tex)
            .setDestinationSlice(Core::TextureSlice())
    ))
        return false;

    if(!graph.addReadbackTextureTask(
        Core::GpuTaskDesc().setIdentity(Name("tests/gpu_persistent_state/rb_mip1_f2")).setMarkerLabel(AStringView("Readback Mip1 F2")),
        Core::GpuReadbackTextureTaskDesc()
            .setSource(*texResFrame2)
            .setSourceSlice(Core::TextureSlice().setMipLevel(1u))
            .setStagingTexture(*rbMip1Tex)
            .setDestinationSlice(Core::TextureSlice())
    ))
        return false;

    if(!ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction))
        return false;

    Array<u32, s_TotalWords> readWords{};
    if(!device->readMappedBuffer(**rbBuf, readWords, 0u))
        return false;
    for(usize idx = 0u; idx < s_HalfWords; ++idx){
        if(readWords[idx] != firstHalfWords[idx] || readWords[s_HalfWords + idx] != secondHalfWords[idx])
            return false;
    }

    Array<u32, static_cast<usize>(s_Mip0Width) * static_cast<usize>(s_Mip0Height)> mip0Pixels{};
    if(!device->readStagingTexture(mip0Pixels, **rbMip0Tex, Core::TextureSlice(), static_cast<usize>(s_Mip0Width) * sizeof(u32), s_Mip0Height))
        return false;
    for(const u32 pixel : mip0Pixels){
        if(pixel != 0xFF0000FFu)
            return false;
    }

    Array<u32, static_cast<usize>(s_Mip1Width) * static_cast<usize>(s_Mip1Height)> mip1Pixels{};
    if(!device->readStagingTexture(mip1Pixels, **rbMip1Tex, Core::TextureSlice(), static_cast<usize>(s_Mip1Width) * sizeof(u32), s_Mip1Height))
        return false;
    for(const u32 pixel : mip1Pixels){
        if(pixel != 0xFF00FF00u)
            return false;
    }

    return true;
}

[[nodiscard]] inline b8 VerifyAutomaticCrossFrameMultiQueueConcurrentHandoff(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr u64 s_BufBytes = 64u;
    const Core::ResourceQueueSharing::Mask concurrentSharing =
        Core::ResourceQueueSharing::Graphics
        | Core::ResourceQueueSharing::AsyncCompute
        | Core::ResourceQueueSharing::Transfer;

    Core::BufferDesc bufDesc;
    bufDesc.setByteSize(s_BufBytes).setQueueSharing(concurrentSharing).setDebugName(Name("tests/gpu_persistent_state/mq_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_BufBytes).setCpuAccess(Core::CpuAccessMode::Read).setQueueSharing(concurrentSharing).setDebugName(Name("tests/gpu_persistent_state/mq_rb"));

    auto gpuBuf = device->createBuffer(bufDesc);
    auto rbBuf = device->createBuffer(rbDesc);
    if(!gpuBuf || !rbBuf)
        return false;

    Core::GraphicsArena& arena = session.allocator.getObjectArena();
    Core::GpuTaskScheduler scheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!scheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuPersistentStateUnitHelpers: Failed to detach device from scheduler"));
    });

    if(!WriteBufferPatternFrame(scheduler, arena, *gpuBuf, 0x3C3C5A5Au, concurrentSharing, Core::GpuQueueCapability::Compute | Core::GpuQueueCapability::Transfer, false))
        return false;

    if(!ReadBufferPatternFrame(*device, scheduler, arena, *gpuBuf, *rbBuf, s_BufBytes, concurrentSharing, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0x3C3C5A5Au))
        return false;

    return true;
}

[[nodiscard]] inline b8 VerifyRejectsUninitializedUnknownReadAndPreservesStateOnUnacceptedAttempt(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr u64 s_BufBytes = 64u;
    Core::BufferDesc bufDesc;
    bufDesc.setByteSize(s_BufBytes).setDebugName(Name("tests/gpu_persistent_state/neg_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_BufBytes).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_persistent_state/neg_rb"));

    auto freshBuf = device->createBuffer(bufDesc);
    auto persistentBuf = device->createBuffer(bufDesc);
    auto rbBuf = device->createBuffer(rbDesc);
    if(!freshBuf || !persistentBuf || !rbBuf)
        return false;

    Core::GraphicsArena& arena = session.allocator.getObjectArena();
    Core::GpuTaskScheduler scheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!scheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuPersistentStateUnitHelpers: Failed to detach device from scheduler"));
    });

    if(ReadBufferPatternFrame(*device, scheduler, arena, *freshBuf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0u))
        return false;

    if(!WriteBufferPatternFrame(scheduler, arena, *persistentBuf, 0x11223344u, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, true))
        return false;

    const auto* const graphics = device->getPhysicalQueueInfo(device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics));
    if(!graphics)
        return false;
    for(const Core::GpuPhysicalQueueInfo& queue : device->getPhysicalQueueTopology().queueSpan()){
        if(queue.familyIndex == graphics->familyIndex || (queue.capabilities & Core::GpuQueueCapability::Transfer) == Core::GpuQueueCapability::None)
            continue;
        if(!ReadBufferPatternFrame(*device, scheduler, arena, *persistentBuf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, false, 0x11223344u, queue.id))
            return false;
        auto otherReadback = device->createBuffer(rbDesc);
        if(!otherReadback || !WriteBufferPatternFrame(scheduler, arena, *freshBuf, 0xA5A55A5Au, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, false, queue.id))
            return false;
        if(!ReadBufferPatternFrame(*device, scheduler, arena, *freshBuf, *otherReadback, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, false, 0xA5A55A5Au))
            return false;
        break;
    }
    if(!ReadBufferPatternFrame(*device, scheduler, arena, *persistentBuf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, false, 0x11223344u))
        return false;

    {
        Core::GpuTaskGraph graph(arena);
        Core::GpuTaskGraphAnalysis analysis(arena);
        Core::GpuTaskGraphQueueAssignments assignments(arena);
        Core::GpuCompiledGraph compiled(arena);
        Core::GpuRecordedGraph recorded(arena);
        Core::GpuGraphSubmissionTransaction transaction(arena);

        const auto bufRes = graph.importBuffer(
            *persistentBuf,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_persistent_state/fail_buf"))
                .setMarkerLabel(AStringView("Fail Packet Buf"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::Unknown)
        );
        if(!bufRes)
            return false;

        Core::GpuTaskSchedulingHint firstHint;
        firstHint.allowPacketMerge = true;
        Core::GpuClearBufferTaskDesc overwriteClear;
        overwriteClear.destination = *bufRes;
        overwriteClear.clearValue = 0xDEADBEEFu;
        const auto overwriteTask = graph.addClearBufferTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_persistent_state/overwrite_task"))
                .setMarkerLabel(AStringView("Overwrite Task"))
                .setScheduling(firstHint),
            overwriteClear
        );
        if(!overwriteTask)
            return false;

        Core::GpuTaskSchedulingHint secondHint;
        secondHint.allowPacketMerge = true;
        secondHint.mergeWithPrevious = true;
        const Core::GpuTaskResourceUse readUse{
            .resource = *bufRes,
            .range = {},
            .requiredState = Core::ResourceStates::ShaderResource,
            .access = Core::GpuTaskResourceAccess::Read,
        };
        const auto failTask = graph.addPayloadTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_persistent_state/fail_task"))
                .setMarkerLabel(AStringView("Fail Record Task"))
                .setScheduling(secondHint)
                .setDependency(*overwriteTask)
                .setResourceUses(Span<const Core::GpuTaskResourceUse>(&readUse, 1u)),
            FailRecordPayload{ .resource = *bufRes }
        );
        if(!failTask)
            return false;

        if(ScheduleAndExecuteFrame(scheduler, graph, analysis, assignments, compiled, recorded, transaction))
            return false;
    }

    if(!ReadBufferPatternFrame(*device, scheduler, arena, *persistentBuf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0x11223344u))
        return false;

    return true;
}

[[nodiscard]] inline b8 VerifyAutoEvictsPersistentStateOnResourceDestructionWithoutAba(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr u64 s_BufBytes = 64u;
    Core::BufferDesc bufDesc;
    bufDesc.setByteSize(s_BufBytes).setDebugName(Name("tests/gpu_persistent_state/aba_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_BufBytes).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_persistent_state/aba_rb"));

    auto bufA = device->createBuffer(bufDesc);
    auto rbBuf = device->createBuffer(rbDesc);
    if(!bufA || !rbBuf)
        return false;

    Core::GraphicsArena& arena = session.allocator.getObjectArena();
    Core::GpuTaskScheduler scheduler(*device);
    ScopeExit detachScheduler([&]()noexcept{
        if(!scheduler.detachDevice(*device))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuPersistentStateUnitHelpers: Failed to detach device from scheduler"));
    });

    const u64 instanceIdA = (*bufA)->getResourceInstanceId();
    if(instanceIdA == 0u)
        return false;

    if(!WriteBufferPatternFrame(scheduler, arena, *bufA, 0x55AA55AAu, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, true))
        return false;

    (*bufA).reset();

    auto bufB = device->createBuffer(bufDesc);
    if(!bufB)
        return false;
    if((*bufB)->getResourceInstanceId() <= instanceIdA)
        return false;

    if(ReadBufferPatternFrame(*device, scheduler, arena, *bufB, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0x55AA55AAu))
        return false;

    if(!WriteBufferPatternFrame(scheduler, arena, *bufB, 0x66BB66BBu, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, true))
        return false;

    if(!ReadBufferPatternFrame(*device, scheduler, arena, *bufB, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0x66BB66BBu))
        return false;

    return true;
}

[[nodiscard]] inline b8 VerifySchedulerLifecycleAttachesDetachesAndClearsPersistentState(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    constexpr u64 s_BufBytes = 64u;
    Core::BufferDesc bufDesc;
    bufDesc.setByteSize(s_BufBytes).setDebugName(Name("tests/gpu_persistent_state/lifecycle_buf"));
    Core::BufferDesc rbDesc;
    rbDesc.setByteSize(s_BufBytes).setCpuAccess(Core::CpuAccessMode::Read).setDebugName(Name("tests/gpu_persistent_state/lifecycle_rb"));

    auto buf = device->createBuffer(bufDesc);
    auto rbBuf = device->createBuffer(rbDesc);
    if(!buf || !rbBuf)
        return false;

    Core::GraphicsArena& arena = session.allocator.getObjectArena();

    {
        Core::GpuTaskScheduler scheduler(*device);
        if(!scheduler.isAttachedTo(*device))
            return false;

        if(!WriteBufferPatternFrame(scheduler, arena, *buf, 0xCAFEBABEu, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, true))
            return false;

        if(!scheduler.detachDevice(*device))
            return false;
        if(scheduler.isAttachedTo(*device))
            return false;

        if(!scheduler.attachDevice(*device))
            return false;
        if(!scheduler.isAttachedTo(*device))
            return false;

        if(ReadBufferPatternFrame(*device, scheduler, arena, *buf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0xCAFEBABEu))
            return false;

        if(!WriteBufferPatternFrame(scheduler, arena, *buf, 0x12345678u, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Transfer, true))
            return false;

        if(!ReadBufferPatternFrame(*device, scheduler, arena, *buf, *rbBuf, s_BufBytes, Core::ResourceQueueSharing::Exclusive, Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Transfer, true, 0x12345678u))
            return false;
    }

    (*buf).reset();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

