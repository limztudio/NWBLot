// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <tests/unit/graphics/resource_test_helpers.h>

#include <core/task/gpu/compiler/compiler.h>
#include <core/task/gpu/compiler/compiler_internal.h>
#include <core/task/gpu/runtime/packet_runtime_internal.h>
#include <core/task/gpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GpuSyncUnitHelpers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 DetachDeviceAndFail(Core::GpuTaskScheduler& scheduler, Core::GraphicsBackend::Device& device)noexcept{
    if(!scheduler.detachDevice(device))
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to detach device from scheduler"));
    return false;
}


struct ClearBufferFromAtomicPayload final{
    Core::GpuGraphResourceId destination;
    const Atomic<u32>* clearValueSource = nullptr;

    [[nodiscard]] Core::GpuTaskCommandRequirements commandRequirements()const noexcept{
        return Core::GpuTaskCommandRequirements{ .requiredCapabilities = Core::GpuQueueCapability::Transfer };
    }

    [[nodiscard]] b8 record(Core::CommandList& commandList, const Core::GpuTaskRecordContext& context)const noexcept{
        Core::Buffer* const dst = context.declarations.bufferForResource(destination);
        if(!dst || !clearValueSource)
            return false;
        const u32 clearValue = clearValueSource->load(MemoryOrder::acquire);
        if(clearValue == 0u)
            return false;
        commandList.clearBufferUInt(*dst, clearValue);
        return true;
    }
};

[[nodiscard]] inline b8 VerifyImportExternalCompletionSupportsHostSignalAndCpuTaskStagesAndRejectsInvalidCombinations(){
    Core::Alloc::GlobalArena arena(Name("tests/gpu_sync/import_meta"));
    Core::Alloc::ScratchArena scratchArena(Name("tests/gpu_sync/import_meta_scratch"));
    Core::CpuTaskScheduler cpuScheduler(0u);
    Core::GpuTaskGraph graph(arena);

    const auto cpuTaskAdmission = cpuScheduler.createExternalTask();
    if(!cpuTaskAdmission)
        return false;
    const Core::CpuTaskHandle cpuTask = *cpuTaskAdmission;
    b8 cpuTaskCompleted = false;
    ScopeExit completeCpuTask([&]()noexcept{
        if(!cpuTaskCompleted && !cpuScheduler.completeExternalTask(cpuTask, false))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to complete external CPU task on scope exit"));
    });

    const Core::GpuHostSignalToken hostSignal{ 11u, 0u, 1u };
    const Core::QueueSubmissionToken gpuToken{ 21u, 0u, 1u, Core::CommandQueue::Graphics };

    const Name hostSigId("tests/gpu_sync/ext_host_signal");
    const auto hostSigExtResult = graph.importHostSignalCompletion(hostSigId, AStringView("Host Signal Ext"), hostSignal);
    if(!hostSigExtResult || !hostSigExtResult->valid())
        return false;
    const Core::GpuExternalCompletionId hostSigExt = *hostSigExtResult;

    const Name cpuExecId("tests/gpu_sync/ext_cpu_exec");
    const auto cpuExecExtResult = graph.importCpuTaskCompletion(cpuExecId, AStringView("CPU Exec Ext"), cpuTask, Core::GpuCpuDependencyStage::Execute);
    if(!cpuExecExtResult || !cpuExecExtResult->valid())
        return false;
    const Core::GpuExternalCompletionId cpuExecExt = *cpuExecExtResult;

    const Name cpuRecordId("tests/gpu_sync/ext_cpu_record");
    const auto cpuRecordExtResult = graph.importCpuTaskCompletion(cpuRecordId, AStringView("CPU Record Ext"), cpuTask, Core::GpuCpuDependencyStage::Record);
    if(!cpuRecordExtResult || !cpuRecordExtResult->valid())
        return false;
    const Core::GpuExternalCompletionId cpuRecordExt = *cpuRecordExtResult;

    const Name unboundId("tests/gpu_sync/ext_unbound");
    const auto unboundExtResult = graph.importExternalCompletion(
        Core::GpuExternalCompletionDesc().setIdentity(unboundId).setMarkerLabel(AStringView("Unbound Ext"))
    );
    if(!unboundExtResult || !unboundExtResult->valid())
        return false;
    const Core::GpuExternalCompletionId unboundExt = *unboundExtResult;

    const Name mixedId("tests/gpu_sync/ext_mixed");
    if(graph.importExternalCompletion(
        Core::GpuExternalCompletionDesc().setIdentity(mixedId).setMarkerLabel(AStringView("Mixed")).setToken(gpuToken).setHostSignal(hostSignal)
    ))
        return false;
    if(graph.importExternalCompletion(
        Core::GpuExternalCompletionDesc().setIdentity(mixedId).setMarkerLabel(AStringView("Mixed Cpu")).setHostSignal(hostSignal).setCpuTask(cpuTask)
    ))
        return false;

    if(graph.importCpuTaskCompletion(cpuExecId, AStringView("Stage Conflict"), cpuTask, Core::GpuCpuDependencyStage::Record))
        return false;
    if(graph.importHostSignalCompletion(cpuExecId, AStringView("Kind Conflict"), hostSignal))
        return false;

    {
        Core::GpuTaskGraph::DeclarationReadView decls(graph);
        if(!decls.valid())
            return false;
        const auto hostView = decls.externalCompletionAt(hostSigExt.index);
        const auto execView = decls.externalCompletionAt(cpuExecExt.index);
        const auto recordView = decls.externalCompletionAt(cpuRecordExt.index);
        const auto unboundView = decls.externalCompletionAt(unboundExt.index);
        if(!hostView.hasHostSignal() || hostView.hasToken() || hostView.hasCpuTask() || !hostView.isBound() || hostView.hostSignal != hostSignal)
            return false;
        if(!execView.hasCpuTask() || execView.cpuDependencyStage != Core::GpuCpuDependencyStage::Execute || !execView.isBound() || execView.cpuTask != cpuTask)
            return false;
        if(!recordView.hasCpuTask() || recordView.cpuDependencyStage != Core::GpuCpuDependencyStage::Record || !recordView.isBound())
            return false;
        if(unboundView.isBound() || unboundView.hasToken() || unboundView.hasHostSignal() || unboundView.hasCpuTask())
            return false;
    }

    const Array<Core::GpuExternalCompletionId, 2u> extDeps = { hostSigExt, cpuExecExt };
    const auto availBufResult = graph.importResource(
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_sync/meta_buf"))
            .setMarkerLabel(AStringView("Meta Buf"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::CopyDest)
            .setInitialAvailabilityCompletion(cpuExecExt)
    );
    if(!availBufResult)
        return false;
    Core::GpuTaskResourceUse bufUse;
    bufUse.resource = *availBufResult;
    bufUse.requiredState = Core::ResourceStates::CopySource;
    bufUse.access = Core::GpuTaskResourceAccess::Read;
    const auto consumerResult = graph.addTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_sync/meta_consumer"))
            .setMarkerLabel(AStringView("Meta Consumer"))
            .setExternalDependencies(extDeps)
            .setResourceUses(Span<const Core::GpuTaskResourceUse>(&bufUse, 1u)),
        Core::GpuTaskCommandRequirements{ .requiredCapabilities = Core::GpuQueueCapability::Graphics }
    );
    if(!consumerResult)
        return false;

    Core::GpuPhysicalQueueInfo gfxQueue;
    gfxQueue.id = Core::GpuPhysicalQueueId{ .index = 0u, .deviceGeneration = 1u };
    gfxQueue.queueClass = Core::CommandQueue::Graphics;
    gfxQueue.capabilities = Core::GpuQueueCapability::Graphics | Core::GpuQueueCapability::Compute | Core::GpuQueueCapability::Transfer;
    gfxQueue.familyIndex = 0u;
    const Core::GpuPhysicalQueueTopology topology{ .queues = &gfxQueue, .queueCount = 1u };
    Core::GpuTaskGraphAnalysis analysis(arena);
    Core::GpuTaskGraphQueueAssignments assignments(arena);
    Core::GpuCompiledGraph compiled(arena);
    Core::GpuTaskGraphCompiler compiler;
    Core::GpuTaskGraphCompileOptions compileOptions;
    compileOptions.allowMetadataOnlyTasks = true;
    if(!compiler.compile(Core::GpuTaskGraph::DeclarationReadView(graph), topology, compileOptions, scratchArena, analysis, assignments, compiled))
        return false;
    {
        Core::GpuTaskGraph::DeclarationReadView decls(graph);
        Core::GpuCompiledGraph::ReadView plan(compiled);
        if(!Core::GpuPacketRuntimeDetail::ValidateExternalDependencyTokens(decls, plan, plan.allPacketRange()))
            return false;
    }

    const Array<Core::GpuExternalCompletionId, 1u> unboundDeps = { unboundExt };
    if(!graph.addTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_sync/unbound_consumer"))
            .setMarkerLabel(AStringView("Unbound Consumer"))
            .setExternalDependencies(unboundDeps),
        Core::GpuTaskCommandRequirements{ .requiredCapabilities = Core::GpuQueueCapability::Graphics }
    ))
        return false;
    if(!compiler.compile(Core::GpuTaskGraph::DeclarationReadView(graph), topology, compileOptions, scratchArena, analysis, assignments, compiled))
        return false;
    {
        Core::GpuTaskGraph::DeclarationReadView decls(graph);
        Core::GpuCompiledGraph::ReadView plan(compiled);
        if(Core::GpuPacketRuntimeDetail::ValidateExternalDependencyTokens(decls, plan, plan.allPacketRange()))
            return false;
    }

    Core::GpuPhysicalQueueInfo wrongGenQueue;
    wrongGenQueue.id = Core::GpuPhysicalQueueId{ .index = 0u, .deviceGeneration = 2u };
    wrongGenQueue.queueClass = Core::CommandQueue::Graphics;
    wrongGenQueue.capabilities = Core::GpuQueueCapability::Graphics;
    wrongGenQueue.familyIndex = 0u;
    const Core::GpuPhysicalQueueTopology wrongGenTopology{ .queues = &wrongGenQueue, .queueCount = 1u };
    if(compiler.compile(Core::GpuTaskGraph::DeclarationReadView(graph), wrongGenTopology, compileOptions, scratchArena, analysis, assignments, compiled))
        return false;

    Core::GpuGraphInitialOwnerHandoffSourceDesc badHandoff;
    badHandoff.sourceQueue = gfxQueue.id;
    badHandoff.destinationQueue = gfxQueue.id;
    badHandoff.completion = hostSigExt;
    badHandoff.minimumCompletionToken = gpuToken;
    if(graph.importResource(
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_sync/bad_handoff_buf"))
            .setMarkerLabel(AStringView("Bad Handoff"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::CopyDest)
            .setInitialOwnerHandoffSources(Span<const Core::GpuGraphInitialOwnerHandoffSourceDesc>(&badHandoff, 1u))
    ))
        return false;

    cpuTaskCompleted = true;
    return cpuScheduler.completeExternalTask(cpuTask, false);
}

[[nodiscard]] inline b8 VerifyEndToEndCpuToGpuExecuteAndGpuToCpuContinuationWithoutMainThreadPolling(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::BufferDesc stagingDesc;
    stagingDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Write);
    Core::BufferDesc gpuDesc;
    gpuDesc.setByteSize(64u).setCanHaveUAVs(true);
    Core::BufferDesc readbackDesc;
    readbackDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Read);

    auto stagingBuf = device->createBuffer(stagingDesc);
    auto gpuBuf = device->createBuffer(gpuDesc);
    auto readbackBuf = device->createBuffer(readbackDesc);
    if(!stagingBuf || !gpuBuf || !readbackBuf)
        return false;

    auto mappedStaging = device->mapBuffer(**stagingBuf, Core::CpuAccessMode::Write);
    if(!mappedStaging || !*mappedStaging)
        return false;
    FOUNDATION_MEMSET(*mappedStaging, 0u, 64u);
    device->unmapBuffer(**stagingBuf);

    Core::GpuTaskScheduler gpuScheduler(*device);
    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    Core::CpuTaskScope scope(session.cpuScheduler);
    auto cpuGateExt = scope.createExternalTask();
    if(!cpuGateExt)
        return false;
    const Core::CpuTaskHandle cpuGateHandle = *cpuGateExt;
    Atomic<b8> cpuProducerFinished{ false };
    auto cpuProducer = scope.submit([device, stagingBuf = *stagingBuf, &cpuProducerFinished]()noexcept{
        auto ptr = device->mapBuffer(*stagingBuf, Core::CpuAccessMode::Write);
        if(ptr && *ptr){
            FOUNDATION_MEMSET(*ptr, 0xA5u, 64u);
            device->unmapBuffer(*stagingBuf);
        }
        cpuProducerFinished.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &cpuGateHandle, 1u);
    if(!cpuProducer)
        return false;

    const auto cpuExecCompletion = graph.importCpuTaskCompletion(
        Name("tests/gpu_sync/e2e_cpu_exec"),
        AStringView("E2E CPU Producer"),
        *cpuProducer,
        Core::GpuCpuDependencyStage::Execute
    );
    if(!cpuExecCompletion)
        return false;

    const auto stagingId = graph.importBuffer(
        *stagingBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_sync/e2e_staging"))
            .setMarkerLabel(AStringView("E2E Staging"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::CopySource)
            .setInitialAvailabilityCompletion(*cpuExecCompletion)
    );
    const auto gpuId = graph.importBuffer(
        *gpuBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_sync/e2e_gpu"))
            .setMarkerLabel(AStringView("E2E GPU"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::Common)
    );
    const auto readbackId = graph.importBuffer(
        *readbackBuf,
        Core::GpuGraphResourceDesc()
            .setIdentity(Name("tests/gpu_sync/e2e_readback"))
            .setMarkerLabel(AStringView("E2E Readback"))
            .setType(Core::GpuGraphResourceType::Buffer)
            .setInitialState(Core::ResourceStates::CopyDest)
            .setExternalFinalState(Core::ResourceStates::CopyDest)
    );
    if(!stagingId || !gpuId || !readbackId)
        return false;

    const Core::GpuCopyBufferTaskRegion copyToGpuRegion{
        .source = *stagingId,
        .sourceOffsetBytes = 0u,
        .destination = *gpuId,
        .destinationOffsetBytes = 0u,
        .dataSizeBytes = 64u,
    };
    const auto uploadTask = graph.addCopyBufferTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_sync/e2e_copy_to_gpu"))
            .setMarkerLabel(AStringView("E2E Copy To GPU")),
        Core::GpuCopyBufferTaskDesc{ .regions = &copyToGpuRegion, .regionCount = 1u }
    );
    if(!uploadTask)
        return false;

    const Core::GpuCopyBufferTaskRegion copyToReadbackRegion{
        .source = *gpuId,
        .sourceOffsetBytes = 0u,
        .destination = *readbackId,
        .destinationOffsetBytes = 0u,
        .dataSizeBytes = 64u,
    };
    const auto readbackTask = graph.addCopyBufferTask(
        Core::GpuTaskDesc()
            .setIdentity(Name("tests/gpu_sync/e2e_copy_to_readback"))
            .setMarkerLabel(AStringView("E2E Copy To Readback"))
            .setDependency(*uploadTask),
        Core::GpuCopyBufferTaskDesc{ .regions = &copyToReadbackRegion, .regionCount = 1u }
    );
    if(!readbackTask)
        return false;

    auto readbackDoneExternal = scope.createExternalTask();
    if(!readbackDoneExternal)
        return false;

    Atomic<b8> workerContinuationMatched{ false };
    Atomic<b8> mainThreadContinuationRan{ false };
    const u32 ownerThreadId = CurrentThreadId();
    u32 mainThreadActualId = 0u;
    const Core::CpuTaskHandle readbackDoneHandle = *readbackDoneExternal;

    auto workerCont = scope.submit([device, readbackBuf = *readbackBuf, &cpuProducerFinished, &workerContinuationMatched]()noexcept{
        if(!cpuProducerFinished.load(MemoryOrder::acquire))
            return;
        Array<u8, 64u> readback{};
        if(!device->readMappedBuffer(*readbackBuf, readback, 0u))
            return;
        for(const u8 byte : readback){
            if(byte != 0xA5u)
                return;
        }
        workerContinuationMatched.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &readbackDoneHandle, 1u);
    if(!workerCont)
        return false;

    const Core::CpuTaskHandle workerContHandle = *workerCont;
    auto mainCont = scope.submit([&mainThreadContinuationRan, &mainThreadActualId]()noexcept{
        mainThreadActualId = CurrentThreadId();
        mainThreadContinuationRan.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{ .cost = Core::CpuTaskCost::Light, .priority = Core::CpuTaskPriority::Critical, .target = Core::CpuTaskTarget::MainThread }, &workerContHandle, 1u);
    if(!mainCont)
        return false;

    if(!gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction)){
        if(!session.cpuScheduler.completeExternalTask(readbackDoneHandle, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to cancel readback completion task after schedule failure"));
        return DetachDeviceAndFail(gpuScheduler, *device);
    }

    Core::GpuTaskGraphTaskCompletionBinding completionBinding;
    completionBinding.bind(*readbackTask, readbackDoneHandle);
    Core::GpuTaskGraphNormalExecutionDesc execDesc;
    execDesc.setCompletionBindings(Span<const Core::GpuTaskGraphTaskCompletionBinding>(&completionBinding, 1u));

    const b8 execStarted = gpuScheduler.executeGraph(execDesc, graph, compiled, recorded, transaction);
    if(!session.cpuScheduler.completeExternalTask(cpuGateHandle, false) || !execStarted)
        return DetachDeviceAndFail(gpuScheduler, *device);

    const Timer start = TimerNow();
    while(!mainThreadContinuationRan.load(MemoryOrder::acquire)){
        if(DurationInMS<u64>(TimerNow(), start) > 10000u)
            return DetachDeviceAndFail(gpuScheduler, *device);
        session.cpuScheduler.pumpMainThread();
        YieldThread();
    }
    scope.wait();

    const b8 detached = gpuScheduler.detachDevice(*device);
    return detached && workerContinuationMatched.load(MemoryOrder::acquire) && mainThreadContinuationRan.load(MemoryOrder::acquire) && mainThreadActualId == ownerThreadId;
}

[[nodiscard]] inline b8 VerifyPreRecordCpuDependencyWaitsCooperativelyAndCancellationCancelsCompletionBindings(){
    Tests::GraphicsUnitHelpers::HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    Core::BufferDesc gpuDesc;
    gpuDesc.setByteSize(64u).setCanHaveUAVs(true);
    Core::BufferDesc readbackDesc;
    readbackDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Read);

    auto gpuBuf = device->createBuffer(gpuDesc);
    auto readbackBuf = device->createBuffer(readbackDesc);
    if(!gpuBuf || !readbackBuf)
        return false;

    Core::GpuTaskScheduler gpuScheduler(*device);
    Core::GpuTaskGraph graph(session.allocator.getObjectArena());
    Core::GpuTaskGraphAnalysis analysis(session.allocator.getObjectArena());
    Core::GpuTaskGraphQueueAssignments assignments(session.allocator.getObjectArena());
    Core::GpuCompiledGraph compiled(session.allocator.getObjectArena());
    Core::GpuRecordedGraph recorded(session.allocator.getObjectArena());
    Core::GpuGraphSubmissionTransaction transaction(session.allocator.getObjectArena());

    {
        Core::CpuTaskScope scope(session.cpuScheduler);
        auto valueGateExt = scope.createExternalTask();
        if(!valueGateExt)
            return DetachDeviceAndFail(gpuScheduler, *device);
        const Core::CpuTaskHandle valueGateHandle = *valueGateExt;
        Atomic<u32> clearValue{ 0u };
        auto valueProducer = scope.submit([&clearValue]()noexcept{
            clearValue.store(0xC0DEC0DEu, MemoryOrder::release);
        }, Core::CpuTaskOptions{}, &valueGateHandle, 1u);
        if(!valueProducer)
            return DetachDeviceAndFail(gpuScheduler, *device);

        const auto recordDep = graph.importCpuTaskCompletion(
            Name("tests/gpu_sync/prerecord_cpu"),
            AStringView("PreRecord CPU Dep"),
            *valueProducer,
            Core::GpuCpuDependencyStage::Record
        );
        const auto gpuId = graph.importBuffer(
            *gpuBuf,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_sync/prerecord_gpu"))
                .setMarkerLabel(AStringView("PreRecord GPU"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::CopyDest)
        );
        const auto readbackId = graph.importBuffer(
            *readbackBuf,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_sync/prerecord_readback"))
                .setMarkerLabel(AStringView("PreRecord Readback"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::CopyDest)
                .setExternalFinalState(Core::ResourceStates::CopyDest)
        );
        if(!recordDep || !gpuId || !readbackId)
            return DetachDeviceAndFail(gpuScheduler, *device);

        Core::GpuTaskResourceUse clearUse;
        clearUse.resource = *gpuId;
        clearUse.requiredState = Core::ResourceStates::CopyDest;
        clearUse.access = Core::GpuTaskResourceAccess::Write;
        const Core::GpuExternalCompletionId recordExtDeps[1u] = { *recordDep };
        const auto clearTask = graph.addPayloadTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_sync/prerecord_clear"))
                .setMarkerLabel(AStringView("PreRecord Clear"))
                .setExternalDependencies(recordExtDeps)
                .setResourceUses(Span<const Core::GpuTaskResourceUse>(&clearUse, 1u)),
            ClearBufferFromAtomicPayload{ .destination = *gpuId, .clearValueSource = &clearValue }
        );
        if(!clearTask)
            return DetachDeviceAndFail(gpuScheduler, *device);

        const Core::GpuCopyBufferTaskRegion copyRegion{
            .source = *gpuId,
            .sourceOffsetBytes = 0u,
            .destination = *readbackId,
            .destinationOffsetBytes = 0u,
            .dataSizeBytes = 64u,
        };
        const auto copyTask = graph.addCopyBufferTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_sync/prerecord_copy"))
                .setMarkerLabel(AStringView("PreRecord Copy"))
                .setDependency(*clearTask),
            Core::GpuCopyBufferTaskDesc{ .regions = &copyRegion, .regionCount = 1u }
        );
        if(!copyTask || !gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction))
            return DetachDeviceAndFail(gpuScheduler, *device);

        auto bindingExt = scope.createExternalTask();
        if(!bindingExt)
            return DetachDeviceAndFail(gpuScheduler, *device);
        Core::GpuTaskGraphTaskCompletionBinding completionBinding;
        completionBinding.bind(*copyTask, *bindingExt);
        Core::GpuTaskGraphNormalExecutionDesc execDesc;
        execDesc.setCompletionBindings(Span<const Core::GpuTaskGraphTaskCompletionBinding>(&completionBinding, 1u));
        if(!session.cpuScheduler.completeExternalTask(valueGateHandle, false))
            return DetachDeviceAndFail(gpuScheduler, *device);
        if(!gpuScheduler.executeGraph(execDesc, graph, compiled, recorded, transaction)){
            if(const u64 attempt = recorded.recordingAttemptGeneration(); attempt != 0u){
                if(!transaction.discardUnaccepted(graph, compiled, attempt))
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to discard unaccepted transaction"));
            }
            return DetachDeviceAndFail(gpuScheduler, *device);
        }

        Atomic<b8> patternOk{ false };
        const Core::CpuTaskHandle dep = *bindingExt;
        auto verifyTask = scope.submit([device, readbackBuf = *readbackBuf, &patternOk]()noexcept{
            Array<u32, 16u> words{};
            if(!device->readMappedBuffer(*readbackBuf, words, 0u))
                return;
            for(const u32 word : words){
                if(word != 0xC0DEC0DEu)
                    return;
            }
            patternOk.store(true, MemoryOrder::release);
        }, Core::CpuTaskOptions{}, &dep, 1u);
        if(!verifyTask)
            return DetachDeviceAndFail(gpuScheduler, *device);
        scope.wait();
        if(!patternOk.load(MemoryOrder::acquire))
            return DetachDeviceAndFail(gpuScheduler, *device);
    }

    const auto runCancellationCheck = [&](const Core::GpuCpuDependencyStage::Enum stage) -> b8{
        graph.reset();
        Core::CpuTaskScope cancelScope(session.cpuScheduler);
        auto canceledCpu = cancelScope.createExternalTask();
        auto bindingExt = cancelScope.createExternalTask();
        if(!canceledCpu || !bindingExt)
            return false;
        if(!session.cpuScheduler.completeExternalTask(*canceledCpu, true))
            return false;

        const auto canceledDep = graph.importCpuTaskCompletion(
            Name("tests/gpu_sync/canceled_cpu"),
            AStringView("Canceled CPU Dep"),
            *canceledCpu,
            stage
        );
        const auto gpuId = graph.importBuffer(
            *gpuBuf,
            Core::GpuGraphResourceDesc()
                .setIdentity(Name("tests/gpu_sync/canceled_gpu"))
                .setMarkerLabel(AStringView("Canceled GPU"))
                .setType(Core::GpuGraphResourceType::Buffer)
                .setInitialState(Core::ResourceStates::CopyDest)
        );
        if(!canceledDep || !gpuId)
            return false;

        const Core::GpuExternalCompletionId extDeps[1u] = { *canceledDep };
        const auto clearTask = graph.addClearBufferTask(
            Core::GpuTaskDesc()
                .setIdentity(Name("tests/gpu_sync/canceled_clear"))
                .setMarkerLabel(AStringView("Canceled Clear"))
                .setExternalDependencies(extDeps),
            Core::GpuClearBufferTaskDesc{ .destination = *gpuId, .clearValue = 1u }
        );
        if(!clearTask || !gpuScheduler.scheduleGraph(graph, Core::GpuTaskGraphCompileOptions{}, analysis, assignments, compiled, recorded, transaction)){
            if(!session.cpuScheduler.completeExternalTask(*bindingExt, true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to cancel completion binding after schedule failure"));
            return false;
        }

        Atomic<b8> continuationRan{ false };
        const Core::CpuTaskHandle dep = *bindingExt;
        auto cont = cancelScope.submit([&continuationRan]()noexcept{
            continuationRan.store(true, MemoryOrder::release);
        }, Core::CpuTaskOptions{}, &dep, 1u);
        if(!cont){
            if(!session.cpuScheduler.completeExternalTask(*bindingExt, true))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("GpuSyncUnitHelpers: Failed to cancel completion binding after submit failure"));
            return false;
        }

        Core::GpuTaskGraphTaskCompletionBinding completionBinding;
        completionBinding.bind(*clearTask, *bindingExt);
        Core::GpuTaskGraphNormalExecutionDesc execDesc;
        execDesc.setCompletionBindings(Span<const Core::GpuTaskGraphTaskCompletionBinding>(&completionBinding, 1u));
        const b8 executeSucceeded = gpuScheduler.executeGraph(execDesc, graph, compiled, recorded, transaction);
        const u64 recordingAttemptGeneration = recorded.recordingAttemptGeneration();
        const b8 discarded = recordingAttemptGeneration == 0u || transaction.discardUnaccepted(graph, compiled, recordingAttemptGeneration);
        if(executeSucceeded || !discarded)
            return false;

        cancelScope.wait();
        return session.cpuScheduler.queryStatus(*bindingExt) == Core::CpuTaskStatus::Canceled && !continuationRan.load(MemoryOrder::acquire);
    };

    const b8 recordCanceledOk = runCancellationCheck(Core::GpuCpuDependencyStage::Record);
    const b8 executeCanceledOk = runCancellationCheck(Core::GpuCpuDependencyStage::Execute);
    const b8 detached = gpuScheduler.detachDevice(*device);
    return recordCanceledOk && executeCanceledOk && detached;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

