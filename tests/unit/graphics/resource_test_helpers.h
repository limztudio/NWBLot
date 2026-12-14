// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/common/log.h>
#include <core/graphics/backend_selection.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/runtime/runtime_standalone_graph.h>
#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GraphicsUnitHelpers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline usize WorkspaceAddress(const Core::GraphicsModuleDetail::StandaloneGraphWorkspacePool::Lease& lease)noexcept{
    return reinterpret_cast<usize>(lease.workspace());
}

struct HeadlessDeviceSession final : NoCopy{
    Core::Alloc::GlobalArena arena;
    Core::GraphicsAllocator allocator;
    Core::CpuTaskScheduler cpuScheduler;
    Core::DeviceCreationParameters params;
    Core::SwapChainRuntimeState swapChainState;
    Core::GraphicsBackend::Backend backend;
    b8 initialized = false;


public:
    explicit HeadlessDeviceSession(const u32 workerCount = 2u, const Core::HardwareRayTracingPolicy::Enum rayTracingPolicy = Core::HardwareRayTracingPolicy::Disabled)
        : arena(Name("tests/unit/graphics/headless"))
        , allocator(arena)
        , cpuScheduler(workerCount)
        , params(allocator.getObjectArena())
        , backend(params, swapChainState, allocator, cpuScheduler)
    {
        params.headlessDevice = true;
        params.hardwareRayTracingPolicy = rayTracingPolicy;
        params.bindlessHeapAbi.resourceSetIndex = 0u;
        params.bindlessHeapAbi.samplerSetIndex = 1u;
        params.bindlessHeapAbi.accelStructSetIndex = 2u;
        params.bindlessHeapAbi.sampledImageBinding = 0u;
        params.bindlessHeapAbi.storageImageBinding = 1u;
        params.bindlessHeapAbi.sampledBufferBinding = 2u;
        params.bindlessHeapAbi.storageBufferBinding = 3u;
        params.bindlessHeapAbi.uniformBufferBinding = 4u;
        params.bindlessHeapAbi.sampledImage2DArrayBinding = 5u;
        params.bindlessHeapAbi.sampledImage3DBinding = 6u;
        params.bindlessHeapAbi.sampledImage2DArrayUintBinding = 7u;
        params.bindlessHeapAbi.sampledImageCubeBinding = 8u;
        params.bindlessHeapAbi.sampledImage1DBinding = 9u;
        params.bindlessHeapAbi.sampledImage2DMSBinding = 10u;
        params.bindlessHeapAbi.sampledImageCubeArrayBinding = 11u;
        params.bindlessHeapAbi.samplerBinding = 0u;
        params.bindlessHeapAbi.accelStructBinding = 0u;
        initialized = backend.createInstance() && backend.createDevice() && backend.getDevice() != nullptr;
    }

    ~HeadlessDeviceSession()noexcept{
        if(!backend.destroy())
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("GraphicsUnitHelpers: Failed to destroy headless device backend"));
    }

    [[nodiscard]] Core::GraphicsBackend::Device* device()const noexcept{ return backend.getDevice(); }
};

[[nodiscard]] inline b8 VerifyReadOnlyDepthRejectsDestructiveActions(){
    HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    const auto depth = device->createTexture(Core::TextureDesc().setFormat(Core::Format::D32).setIsRenderTarget(true));
    if(!depth)
        return false;
    const auto framebuffer = device->createFramebuffer(Core::FramebufferDesc().setDepthAttachment(Core::FramebufferAttachment().setTexture(**depth).setIsReadOnly(true)));
    const auto queue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    const auto cmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
    if(!framebuffer || !cmd)
        return false;

    const auto verifyPass = [&](const Core::RenderPassAttachmentActions actions, const b8 accepted){
        Core::RenderPassParameters params{};
        params.depthAttachmentActions = actions;
        (*cmd)->open();
        (*cmd)->beginTrackingTextureState(**depth, Core::s_AllSubresources, Core::ResourceStates::DepthRead);
        (*cmd)->beginRenderPass(**framebuffer, params);
        const b8 active = (*cmd)->isRenderPassActive();
        if(active)
            (*cmd)->endRenderPass();
        (*cmd)->close();
        return active == accepted && (*cmd)->commandRecordingFailed() == !accepted;
    };
    return
        verifyPass({ .loadAction = Core::RenderPassLoadAction::Discard }, false)
        && verifyPass({ .storeAction = Core::RenderPassStoreAction::Discard }, false)
        && verifyPass({ .loadAction = Core::RenderPassLoadAction::Clear }, false)
        && verifyPass({}, true)
        && verifyPass({ .storeAction = Core::RenderPassStoreAction::None }, true)
    ;
}

[[nodiscard]] inline b8 VerifyHostSignalDelaysGpuSubmissionUntilSignaledAndReusesSlot(){
    HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    const Core::GpuPhysicalQueueId queue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    if(!queue.valid())
        return false;

    Core::BufferDesc gpuDesc;
    gpuDesc.setByteSize(256u).enableAutomaticStateTracking(Core::ResourceStates::CopyDest);
    Core::BufferDesc readbackDesc;
    readbackDesc.setByteSize(256u).setCpuAccess(Core::CpuAccessMode::Read).enableAutomaticStateTracking(Core::ResourceStates::CopyDest);
    const auto gpuBuf = device->createBuffer(gpuDesc);
    const auto readbackBuf = device->createBuffer(readbackDesc);
    const auto cmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
    const auto hostSignal = device->allocateHostSignal();
    if(!gpuBuf || !readbackBuf || !cmd || !hostSignal || !hostSignal->valid())
        return false;
    if(device->isHostSignalSignaled(*hostSignal))
        return false;

    (*cmd)->open();
    (*cmd)->clearBufferUInt(**gpuBuf, 0xCAFEBABEu);
    (*cmd)->copyBuffer(**readbackBuf, **gpuBuf, 0u, 0u, sizeof(u32));
    (*cmd)->close();

    Core::CommandList* const rawCmd = cmd->get();
    Core::QueueSubmissionDesc submitDesc;
    submitDesc.setWaitHostSignals(&(*hostSignal), 1u);
    const auto receipt = device->executeCommandLists(&rawCmd, 1u, queue, submitDesc);
    if(!receipt || !receipt->token.valid())
        return false;

    const b8 prematureComplete = device->isSubmissionTokenComplete(receipt->token);
    if(prematureComplete)
        return false;

    Futex gateMutex;
    ConditionVariableAny gateCv;
    b8 gateOpen = false;
    Atomic<b8> workerSignaled{ false };
    const auto worker = session.cpuScheduler.submit([device, token = *hostSignal, &gateMutex, &gateCv, &gateOpen, &workerSignaled](){
        {
            UniqueLock<Futex> lock(gateMutex);
            gateCv.wait(lock, [&gateOpen]()noexcept{ return gateOpen; });
        }
        workerSignaled.store(device->signalHostSignal(token), MemoryOrder::release);
    });
    if(!worker)
        return false;

    {
        UniqueLock<Futex> lock(gateMutex);
        gateOpen = true;
    }
    gateCv.notify_all();

    const b8 gpuCompleted = device->waitForSubmissionToken(receipt->token);
    session.cpuScheduler.wait(*worker);
    if(!gpuCompleted || !workerSignaled.load(MemoryOrder::acquire))
        return false;
    if(!device->isHostSignalSignaled(*hostSignal))
        return false;
    if(device->signalHostSignal(*hostSignal))
        return false;

    u32 readWord = 0u;
    if(!device->readMappedBuffer(**readbackBuf, readWord, 0u) || readWord != 0xCAFEBABEu)
        return false;

    const auto reusedSignal = device->allocateHostSignal();
    if(!reusedSignal || !reusedSignal->valid())
        return false;
    return reusedSignal->slotIndex == hostSignal->slotIndex && reusedSignal->value == hostSignal->value + 1u;
}

[[nodiscard]] inline b8 VerifySubmissionCompletionTaskTriggersAsyncCpuContinuationWithoutPolling(){
    HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    const Core::GpuPhysicalQueueId queue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    Core::BufferDesc gpuDesc;
    gpuDesc.setByteSize(256u).enableAutomaticStateTracking(Core::ResourceStates::CopyDest);
    const auto gpuBuf = device->createBuffer(gpuDesc);
    const auto cmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
    const auto hostSignal = device->allocateHostSignal();
    if(!gpuBuf || !cmd || !hostSignal)
        return false;

    (*cmd)->open();
    (*cmd)->clearBufferUInt(**gpuBuf, 42u);
    (*cmd)->close();

    Core::CommandList* const rawCmd = cmd->get();
    Core::QueueSubmissionDesc submitDesc;
    submitDesc.setWaitHostSignals(&(*hostSignal), 1u);
    const auto receipt = device->executeCommandLists(&rawCmd, 1u, queue, submitDesc);
    if(!receipt || !receipt->token.valid())
        return false;

    const auto gpuDone = device->createSubmissionCompletionTask(receipt->token);
    if(!gpuDone || !gpuDone->valid())
        return false;

    Atomic<b8> continuationRan{ false };
    Atomic<b8> tokenCompleteInContinuation{ false };
    const auto continuation = session.cpuScheduler.submit(
        [device, token = receipt->token, &continuationRan, &tokenCompleteInContinuation](){
            tokenCompleteInContinuation.store(device->isSubmissionTokenComplete(token), MemoryOrder::release);
            continuationRan.store(true, MemoryOrder::release);
        },
        *gpuDone
    );
    if(!continuation)
        return false;

    if(continuationRan.load(MemoryOrder::acquire) || session.cpuScheduler.isComplete(*continuation))
        return false;

    if(!device->signalHostSignal(*hostSignal))
        return false;

    session.cpuScheduler.wait(*continuation);
    if(!continuationRan.load(MemoryOrder::acquire) || !tokenCompleteInContinuation.load(MemoryOrder::acquire))
        return false;

    const auto alreadyCompleteTask = device->createSubmissionCompletionTask(receipt->token);
    if(!alreadyCompleteTask || !session.cpuScheduler.isComplete(*alreadyCompleteTask))
        return false;
    return device->waitForIdle();
}

[[nodiscard]] inline b8 VerifyCommandListSubmissionCallbackFiresOnAcceptAndOnDiscard(){
    HeadlessDeviceSession session(1u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    const Core::GpuPhysicalQueueId queue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    Core::BufferDesc gpuDesc;
    gpuDesc.setByteSize(256u).enableAutomaticStateTracking(Core::ResourceStates::CopyDest);
    const auto gpuBuf = device->createBuffer(gpuDesc);
    const auto cmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
    if(!gpuBuf || !cmd)
        return false;

    struct CallbackRecord{
        Atomic<u32> acceptedCount{ 0u };
        Atomic<u32> discardedCount{ 0u };
        Core::QueueSubmissionToken acceptedToken{};
    };

    CallbackRecord acceptRecord;
    Core::CommandListSubmissionCallback acceptCb;
    acceptCb.context = &acceptRecord;
    acceptCb.onAccepted = [](void* const ctx, const Core::QueueSubmissionToken& token)noexcept{
        auto& rec = *static_cast<CallbackRecord*>(ctx);
        rec.acceptedToken = token;
        rec.acceptedCount.fetch_add(1u, MemoryOrder::acq_rel);
    };
    acceptCb.onDiscarded = [](void* const ctx)noexcept{
        static_cast<CallbackRecord*>(ctx)->discardedCount.fetch_add(1u, MemoryOrder::acq_rel);
    };

    (*cmd)->open();
    (*cmd)->clearBufferUInt(**gpuBuf, 7u);
    if(!(*cmd)->addSubmissionCallback(acceptCb))
        return false;
    (*cmd)->close();

    Core::CommandList* const rawCmd = cmd->get();
    const auto receipt = device->executeCommandLists(&rawCmd, 1u, queue, Core::QueueSubmissionDesc{});
    if(!receipt || !receipt->token.valid())
        return false;
    if(acceptRecord.acceptedCount.load(MemoryOrder::acquire) != 1u || acceptRecord.discardedCount.load(MemoryOrder::acquire) != 0u)
        return false;
    if(acceptRecord.acceptedToken != receipt->token)
        return false;

    if(!device->waitForIdle())
        return false;

    CallbackRecord discardRecord;
    Core::CommandListSubmissionCallback discardCb;
    discardCb.context = &discardRecord;
    discardCb.onAccepted = acceptCb.onAccepted;
    discardCb.onDiscarded = acceptCb.onDiscarded;

    (*cmd)->open();
    (*cmd)->clearBufferUInt(**gpuBuf, 9u);
    if(!(*cmd)->addSubmissionCallback(discardCb))
        return false;
    (*cmd)->close();
    (*cmd)->open();
    (*cmd)->close();

    return discardRecord.discardedCount.load(MemoryOrder::acquire) == 1u && discardRecord.acceptedCount.load(MemoryOrder::acquire) == 0u;
}

[[nodiscard]] inline b8 VerifyCreateHostSignalForCpuTaskBridgesAsyncCpuWorkToGpuWithoutMainThreadWait(){
    HeadlessDeviceSession session(2u);
    Core::GraphicsBackend::Device* const device = session.device();
    if(!session.initialized || !device)
        return false;

    if(device->createHostSignalForCpuTask(Core::CpuTaskHandle{}))
        return false;

    Core::CpuTaskScheduler foreignScheduler(0u);
    if(auto foreignExt = foreignScheduler.createExternalTask()){
        const b8 attachedForeign = device->createHostSignalForCpuTask(*foreignExt).has_value();
        if(!foreignScheduler.completeExternalTask(*foreignExt, false))
            return false;
        if(attachedForeign)
            return false;
    }

    Core::CpuTaskScope scope(session.cpuScheduler);
    auto doneExt = scope.createExternalTask();
    if(!doneExt || !session.cpuScheduler.completeExternalTask(*doneExt, false))
        return false;
    auto doneSignal = device->createHostSignalForCpuTask(*doneExt);
    if(!doneSignal || doneSignal->has_value())
        return false;

    auto canceledExt = scope.createExternalTask();
    if(!canceledExt || !session.cpuScheduler.completeExternalTask(*canceledExt, true))
        return false;
    if(device->createHostSignalForCpuTask(*canceledExt))
        return false;

    Core::BufferDesc stagingDesc;
    stagingDesc.setByteSize(64u).setCpuAccess(Core::CpuAccessMode::Write).setStructStride(0u);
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

    const Core::GpuPhysicalQueueId queue = device->getPrimaryPhysicalQueue(Core::CommandQueue::Graphics);
    auto cmd = device->createCommandList(Core::CommandListParameters().setPhysicalQueue(queue));
    if(!cmd)
        return false;

    Futex gateMutex;
    ConditionVariableAny gateCv;
    b8 gateOpen = false;
    auto cpuProducer = scope.submit([device, stagingBuf = *stagingBuf, &gateMutex, &gateCv, &gateOpen]()noexcept{
        {
            UniqueLock<Futex> lock(gateMutex);
            gateCv.wait(lock, [&gateOpen]()noexcept{ return gateOpen; });
        }
        auto ptr = device->mapBuffer(*stagingBuf, Core::CpuAccessMode::Write);
        if(ptr && *ptr){
            FOUNDATION_MEMSET(*ptr, 0x55u, 64u);
            device->unmapBuffer(*stagingBuf);
        }
    });
    if(!cpuProducer)
        return false;

    auto hostSignal = device->createHostSignalForCpuTask(*cpuProducer);
    if(!hostSignal || !hostSignal->has_value())
        return false;

    (*cmd)->open();
    (*cmd)->copyBuffer(**gpuBuf, **stagingBuf, 0u, 0u, 64u);
    (*cmd)->copyBuffer(**readbackBuf, **gpuBuf, 0u, 0u, 64u);
    (*cmd)->close();

    Core::CommandList* const rawCmd = cmd->get();
    Core::QueueSubmissionDesc submitDesc;
    submitDesc.setWaitHostSignals({ &**hostSignal, 1u });
    const auto receipt = device->executeCommandLists(&rawCmd, 1u, queue, submitDesc);
    {
        UniqueLock<Futex> lock(gateMutex);
        gateOpen = true;
    }
    gateCv.notify_all();
    if(!receipt || !receipt->token.valid())
        return false;

    auto gpuDone = device->createSubmissionCompletionTask(receipt->token, &scope);
    if(!gpuDone)
        return false;

    Atomic<b8> readbackMatched{ false };
    const Core::CpuTaskHandle dep = *gpuDone;
    auto verifyTask = scope.submit([device, readbackBuf = *readbackBuf, &readbackMatched]()noexcept{
        Array<u8, 64u> readback{};
        if(!device->readMappedBuffer(*readbackBuf, readback, 0u))
            return;
        for(const u8 byte : readback){
            if(byte != 0x55u)
                return;
        }
        readbackMatched.store(true, MemoryOrder::release);
    }, Core::CpuTaskOptions{}, &dep, 1u);
    if(!verifyTask)
        return false;

    scope.wait();
    return readbackMatched.load(MemoryOrder::acquire) && device->isHostSignalSignaled(**hostSignal);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

