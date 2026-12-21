// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "runtime.h"
#include "runtime_internal.h"
#include "runtime_standalone_graph.h"
#include "profile_names.h"

#include <core/graphics/backend_contract.h>
#include <core/graphics/backend_selection.h>
#include <core/common/log.h>
#include <core/task/gpu/scheduler.h>
#include <core/telemetry/session.h>

#include <global/environment.h>
#include <global/exception.h>
#include <global/termination.h>
#include <global/platform.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS) && (defined(__x86_64__) || defined(_M_X64))
#include <windows.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static_assert(GraphicsContract::BackendApi<GraphicsBackend::Backend>);
static_assert(GraphicsContract::DeviceApi<GraphicsBackend::Device>);
static_assert(GraphicsContract::CommandListApi<GraphicsBackend::CommandList>);

static_assert(GraphicsContract::DescribedResourceApi<GraphicsBackend::Heap, HeapDesc>);
static_assert(GraphicsContract::TextureApi<GraphicsBackend::Texture>);
static_assert(GraphicsContract::DescribedResourceApi<GraphicsBackend::StagingTexture, TextureDesc>);
static_assert(GraphicsContract::BufferApi<GraphicsBackend::Buffer>);
static_assert(GraphicsContract::ShaderApi<GraphicsBackend::Shader>);
static_assert(GraphicsContract::DescribedResourceApi<GraphicsBackend::Sampler, SamplerDesc>);
static_assert(GraphicsContract::InputLayoutApi<GraphicsBackend::InputLayout>);
static_assert(GraphicsContract::FramebufferApi<GraphicsBackend::Framebuffer>);
static_assert(GraphicsContract::RayTracingOpacityMicromapApi<GraphicsBackend::RayTracingOpacityMicromap>);
static_assert(GraphicsContract::RayTracingAccelStructApi<GraphicsBackend::RayTracingAccelStruct>);
static_assert(GraphicsContract::BindingLayoutApi<GraphicsBackend::BindingLayout>);
static_assert(GraphicsContract::GraphicsPipelineApi<GraphicsBackend::GraphicsPipeline>);
static_assert(GraphicsContract::ComputePipelineApi<GraphicsBackend::ComputePipeline>);
static_assert(GraphicsContract::MeshletPipelineApi<GraphicsBackend::MeshletPipeline>);
static_assert(GraphicsContract::RayTracingShaderTableApi<GraphicsBackend::RayTracingShaderTable>);
static_assert(GraphicsContract::RayTracingPipelineApi<GraphicsBackend::RayTracingPipeline>);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_graphics_runtime_contract{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
concept GraphicsRuntimeApi = requires(const T& graphics){
    { graphics.getDevice() }->SameAs<GraphicsBackend::Device&>;
};

static_assert(GraphicsRuntimeApi<GraphicsRuntime>);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_graphics_feature_queries{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


constexpr u32 s_DefaultWaveLaneCount = 64u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GraphicsRuntime::GraphicsRuntime(GraphicsAllocator& allocator, CpuTaskScheduler& cpuScheduler, GpuTaskScheduler& gpuTasks, Perf::TimingSink& gpuTiming, Perf::TimingSink* const cpuTiming)
    : m_allocator(allocator)
    , m_cpuScheduler(cpuScheduler)
    , m_gpuTasks(gpuTasks)
    , m_frameTaskProfileLabel(cpuScheduler.registerProfileLabel(GraphicsProfileScope::s_GraphicsFrameTaskProfileName))
    , m_deviceCreationParams(m_allocator.getObjectArena())
    , m_gpuTiming(m_allocator.getObjectArena(), gpuTiming)
    , m_cpuTiming(cpuTiming)
    , m_backend(MakeNotNullUnique(MakeGlobalUnique<Backend>(m_allocator.getObjectArena(), m_deviceCreationParams, m_swapChainState, m_allocator, m_cpuScheduler)))
    , m_standaloneGraphWorkspaces(MakeNotNullUnique(MakeGlobalUnique<GraphicsModuleDetail::StandaloneGraphWorkspacePool>(m_allocator.getObjectArena(), m_allocator.getObjectArena())))
    , m_standaloneGraph(*this, *m_standaloneGraphWorkspaces, m_cpuScheduler)
    , m_renderPasses(m_allocator.getObjectArena())
    , m_swapChainFramebuffers(m_allocator.getObjectArena())
    , m_windowTitle(m_allocator.getObjectArena())
#if !defined(NWB_FINAL)
    , m_shaderInvalidationListeners(m_allocator.getObjectArena())
#endif
{
    m_deviceCreationParams.hardwareRayTracingPolicy = HardwareRayTracingPolicy::Automatic;
#if defined(FOUNDATION_PLATFORM_WINDOWS) && (defined(__x86_64__) || defined(_M_X64))
    USHORT processMachine = IMAGE_FILE_MACHINE_UNKNOWN;
    USHORT nativeMachine = IMAGE_FILE_MACHINE_UNKNOWN;
    if(IsWow64Process2(GetCurrentProcess(), &processMachine, &nativeMachine) && nativeMachine == IMAGE_FILE_MACHINE_ARM64)
        m_deviceCreationParams.enableNativeMeshShaders = false;
#endif
    m_swapChainState.backBufferFormat = m_deviceCreationParams.swapChainFormat;
}

GraphicsRuntime::~GraphicsRuntime()noexcept(false){
    const auto detachDevice = [this]()noexcept{
        if(auto* device = m_backend->getDevice(); device && m_gpuTasks.isAttachedTo(*device)){
            if(!m_gpuTasks.detachDevice(*device))
                TerminateInvariant();
        }
    };
    if(UncaughtExceptionCount() > 0){
        detachDevice();
        return;
    }

    ScopeExit detachOnFailure(detachDevice);

    FOUNDATION_FATAL_ASSERT_MSG(destroy(), FOUNDATION_TEXT("Graphics destruction requires either a completed device join or terminal device loss"));
    detachOnFailure.release();
}

b8 GraphicsRuntime::init(const WindowSurfaceData& data){
    if(!registerCpuTimingScopes())
        return false;

    m_lastPresentationReceipt.reset();
    m_acquiredPresentationFrame = {};
    m_deviceCreationParams.headlessDevice = false;
    m_hasPresentedFrame = false;

    m_swapChainState.backBufferWidth = data.width();
    m_swapChainState.backBufferHeight = data.height();
    m_swapChainState.backBufferFormat = m_deviceCreationParams.swapChainFormat;
    m_swapChainState.outputMode = SwapChainOutputMode::SDR;

    m_backend->setPlatformSurfaceParam(data.surfaceParam());

    if(!initializeBackendInstanceAndDevice())
        return false;

    if(!m_backend->createSwapChain())
        return false;

    m_windowVisible = data.width() != 0u && data.height() != 0u;
    m_windowIsInFocus = true;
    if(!backBufferResized()){
        requestDeviceRecreation();
        return false;
    }
    m_previousFrameTimestamp = TimerNow();

    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("GraphicsRuntime: window device and swap chain created ({}x{})"), data.width(), data.height());
    return true;
}

b8 GraphicsRuntime::initHeadless(){
    if(!registerCpuTimingScopes())
        return false;

    m_lastPresentationReceipt.reset();
    m_acquiredPresentationFrame = {};
    m_deviceCreationParams.headlessDevice = true;
    m_hasPresentedFrame = false;
    m_windowVisible = false;
    m_windowIsInFocus = false;

    return initializeBackendInstanceAndDevice();
}

void GraphicsRuntime::requestDeviceRecreation()const{
    if(m_deviceRecreationRequested)
        return;

    m_deviceRecreationRequested = true;
    NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("GraphicsRuntime: device recreation requested; ending the current graphics session before another submission."));
}

b8 GraphicsRuntime::updateWindowState(u32 width, u32 height, b8 windowVisible, b8 windowIsInFocus){
    if(m_deviceRecreationRequested)
        return false;
    if(auto* device = m_backend->getDevice(); device && device->requiresRecreation()){
        requestDeviceRecreation();
        return false;
    }

    m_windowVisible = windowVisible;
    m_windowIsInFocus = windowIsInFocus;

    if(!m_windowVisible)
        return true;

    if(width == 0 || height == 0){
        m_windowVisible = false;
        return true;
    }

    if(static_cast<i32>(m_swapChainState.backBufferWidth) != static_cast<i32>(width) || static_cast<i32>(m_swapChainState.backBufferHeight) != static_cast<i32>(height)){
        if(!resizeBackBuffer(width, height))
            return false;
    }

    return true;
}

b8 GraphicsRuntime::destroy(){
    m_lastPresentationReceipt.reset();

    auto transitionTicket = m_backend->prepareSwapChainTransition(SwapChainTransitionKind::Destroy);
    if(!transitionTicket){
        m_deviceRecreationRequested = true;
        return false;
    }

    m_acquiredPresentationFrame = {};
    m_renderPasses.invalidateResources();
    m_renderPasses.clear();
    m_gpuTiming.resetQueries();

    m_swapChainFramebuffers.clear();
    if(!m_standaloneGraphWorkspaces->releaseCommandListCaches()){
        requestDeviceRecreation();
        return false;
    }
    GraphicsBackend::Device* const device = m_backend->getDevice();
    const b8 detachScheduler = device && m_gpuTasks.isAttachedTo(*device);
    if(detachScheduler && !m_gpuTasks.detachDevice(*device)){
        requestDeviceRecreation();
        return false;
    }
    if(!m_backend->commitDestroy(Move(*transitionTicket))){
        if(detachScheduler && m_backend->getDevice() == device && !m_gpuTasks.attachDevice(*device))
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("GraphicsRuntime: failed to restore the GPU scheduler after device teardown was rejected."));
        requestDeviceRecreation();
        return false;
    }
    m_instanceCreated = false;
    m_adhdDispatchProfile = {};
    m_deviceRecreationRequested = false;
    return true;
}

b8 GraphicsRuntime::waitForIdle(){
    if(auto* device = m_backend->getDevice()){
        if(m_gpuTasks.isAttachedTo(*device))
            return m_gpuTasks.wait();
        return device->waitForIdle();
    }
    return true;
}

b8 GraphicsRuntime::isDeviceLost()const noexcept{
    if(const auto* device = m_backend->getDevice())
        return device->isDeviceLost();
    return false;
}

GraphicsBackend::Device& GraphicsRuntime::getDevice()const noexcept{
    return *MakeNotNull(m_backend->getDevice());
}

Expected<GraphicsVector<AdapterInfo>> GraphicsRuntime::enumerateAdapters(){
    return m_backend->enumerateAdapters();
}

Expected<AdapterInfo> GraphicsRuntime::getSelectedAdapterInfo()const{
    return m_backend->getSelectedAdapterInfo();
}

b8 GraphicsRuntime::queryFeatureSupport(const Feature::Enum feature)const noexcept{
    auto& device = getDevice();
    return device.queryFeatureSupport(feature);
}

u32 GraphicsRuntime::queryWaveLaneCount()const noexcept{
    const auto info = getDevice().getWaveLaneCounts();
    if(info.maxWaveLaneCount > 0u)
        return info.maxWaveLaneCount;
    return __hidden_graphics_feature_queries::s_DefaultWaveLaneCount;
}

void GraphicsRuntime::addRenderPassToBack(IRenderPass& pass){
    m_renderPasses.addToBack(pass, m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight, m_deviceCreationParams.swapChainSampleCount);
}

void GraphicsRuntime::removeRenderPass(IRenderPass& pass){
    const b8 deviceIdle = waitForIdle();
    GraphicsBackend::Device* const device = m_backend->getDevice();
    FOUNDATION_FATAL_ASSERT_MSG(deviceIdle || (device && device->isDeviceLost()), FOUNDATION_TEXT("Render-pass removal requires either a completed device join or terminal device loss"));

    m_renderPasses.remove(pass);
}

QueueSubmissionPreSubmitHook GraphicsRuntime::claimFramePresentationSignal()noexcept{
    return m_backend->claimFramePresentationSignal();
}

b8 GraphicsRuntime::confirmFramePresentationSignal(const QueueSubmissionPreSubmitHook& claim, const QueueSubmissionToken& token)noexcept{
    return m_backend->confirmFramePresentationSignal(claim, token);
}

b8 GraphicsRuntime::cancelFramePresentationSignal(const QueueSubmissionPreSubmitHook& claim){
    return m_backend->cancelFramePresentationSignal(claim);
}

void GraphicsRuntime::clearTaskGraphPresentationContributor(const IGpuTaskGraphPresentationContributor& contributor)noexcept{
    if(m_taskGraphPresentationContributor == &contributor)
        m_taskGraphPresentationContributor = nullptr;
}

void GraphicsRuntime::clearTaskGraphOutputLayerContributor(const IGpuTaskGraphOutputLayerContributor& contributor)noexcept{
    if(m_taskGraphOutputLayerContributor == &contributor)
        m_taskGraphOutputLayerContributor = nullptr;
}

void GraphicsRuntime::clearInstanceTransformPatchContributor(const IGpuTaskGraphInstanceTransformPatchContributor& contributor)noexcept{
    if(m_instanceTransformPatchContributor == &contributor)
        m_instanceTransformPatchContributor = nullptr;
}

void GraphicsRuntime::clearDebugLineProvider(const IDebugLineProvider& provider)noexcept{
    if(m_debugLineProvider == &provider)
        m_debugLineProvider = nullptr;
}

TStringView GraphicsRuntime::getRendererString()const noexcept{
    return m_backend->getRendererString();
}

void GraphicsRuntime::getWindowDimensions(i32& width, i32& height)const noexcept{
    width = m_swapChainState.backBufferWidth;
    height = m_swapChainState.backBufferHeight;
}

void GraphicsRuntime::getDPIScaleInfo(f32& x, f32& y)const noexcept{
    x = m_dpiScaleFactorX;
    y = m_dpiScaleFactorY;
}

void GraphicsRuntime::setWindowTitle(const TStringView title){
    if(m_windowTitle == title)
        return;

    m_windowTitle = title;
}

#if defined(FOUNDATION_UNICODE)
void GraphicsRuntime::setWindowTitle(const AStringView title){
    const GraphicsTString converted = ConvertString(m_allocator.getObjectArena(), title);
    setWindowTitle(TStringView(converted));
}
#endif

void GraphicsRuntime::setPointerScaleChangedCallback(PointerScaleChangedCallback callback, void* userData){
    m_pointerScaleChangedCallback = callback;
    m_pointerScaleChangedUserData = userData;
    notifyPointerScaleChanged();
}

Expected<CooperativeVectorDeviceFeatures> GraphicsRuntime::queryCoopVecFeatures()const{
    auto& device = getDevice();
    return device.queryCoopVecFeatures();
}

Expected<usize> GraphicsRuntime::getCoopVecMatrixSize(CooperativeVectorDataType::Enum type, CooperativeVectorMatrixLayout::Enum layout, i32 rows, i32 columns)const{
    auto& device = getDevice();
    return device.getCoopVecMatrixSize(type, layout, rows, columns);
}

void GraphicsRuntime::notifyPointerScaleChanged()const{
    if(!m_pointerScaleChangedCallback)
        return;

    m_pointerScaleChangedCallback(m_pointerScaleChangedUserData, m_dpiScaleFactorX, m_dpiScaleFactorY);
}

void GraphicsRuntime::unregisterShaderInvalidationListener(const u64 listenerId)noexcept{
#if !defined(NWB_FINAL)
    if(listenerId == 0u)
        return;
    FutexGuard guard(m_shaderInvalidationMutex);
    for(usize i = 0u; i < m_shaderInvalidationListeners.size(); ++i){
        if(m_shaderInvalidationListeners[i].id == listenerId){
            m_shaderInvalidationListeners.erase(m_shaderInvalidationListeners.begin() + static_cast<isize>(i));
            return;
        }
    }
#else
    (void)listenerId;
#endif
}

u32 GraphicsRuntime::notifyShaderInvalidated(const Name shaderAssetId){
#if !defined(NWB_FINAL)
    if(shaderAssetId == s_NameNone)
        return 0u;

    Vector<ShaderInvalidationListener, Alloc::GlobalArena> primaryListeners(m_allocator.getObjectArena());
    {
        FutexGuard guard(m_shaderInvalidationMutex);
        primaryListeners.reserve(m_shaderInvalidationListeners.size());
        for(const ShaderInvalidationListenerEntry& entry : m_shaderInvalidationListeners){
            if(entry.primary)
                primaryListeners.push_back(entry.primary);
        }
    }

    u32 totalRemoved = 0u;
    for(ShaderInvalidationListener& listener : primaryListeners)
        totalRemoved += listener(shaderAssetId);

    return totalRemoved;
#else
    (void)shaderAssetId;
    return 0u;
#endif
}

#if !defined(NWB_FINAL)
u64 GraphicsRuntime::registerShaderInvalidationListenerImpl(ShaderInvalidationListener&& listener){
    FutexGuard guard(m_shaderInvalidationMutex);
    const u64 id = m_nextShaderInvalidationListenerId++;
    ShaderInvalidationListenerEntry entry;
    entry.id = id;
    entry.primary = Move(listener);
    m_shaderInvalidationListeners.push_back(Move(entry));
    return id;
}
#endif

b8 GraphicsRuntime::initializeBackendInstanceAndDevice(){
    m_adhdDispatchProfile = {};
    if(!m_instanceCreated){
        if(!m_backend->createInstance())
            return false;
        m_instanceCreated = true;
    }

    if(!m_backend->createDevice())
        return false;
    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("GraphicsRuntime: created device '{}'"), m_backend->getRendererString());
    if(!m_gpuTasks.attachDevice(getDevice())){
        requestDeviceRecreation();
        return false;
    }

    const auto profile = ReadEnvironmentVariable(m_allocator.getObjectArena(), "NWB_ADHD_DISPATCH_PROFILE");
    if(profile && *profile && !(**profile).empty()){
        if(const auto adapter = getSelectedAdapterInfo(); adapter && adapter->hasUUID)
            m_adhdDispatchProfile = ::AdhdDispatchProfile::Parse(**profile, adapter->uuid, adapter->driverVersion);
    }

    m_deviceRecreationRequested = false;
    m_previousFrameTimestamp = TimerNow();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

