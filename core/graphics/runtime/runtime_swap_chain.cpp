// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "runtime.h"
#include "runtime_internal.h"

#include <core/graphics/backend_selection.h>
#include <core/common/log.h>
#include <core/task/gpu/scheduler.h>
#include <core/telemetry/session.h>

#include <global/exception.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Texture* GraphicsRuntime::getBackBuffer(u32 index)const noexcept{
    return m_backend->getBackBuffer(index);
}

u32 GraphicsRuntime::getBackBufferCount()const noexcept{
    return m_backend->getBackBufferCount();
}

Expected<BufferHandle> GraphicsRuntime::createBuffer(const BufferDesc& desc)const{
    return getDevice().createBuffer(desc);
}

Expected<TextureHandle> GraphicsRuntime::createTexture(const TextureDesc& desc)const{
    return getDevice().createTexture(desc);
}

Expected<SwapChainTransitionTicket> GraphicsRuntime::backBufferResizing(){
    auto ticket = m_backend->prepareSwapChainTransition(SwapChainTransitionKind::Resize);
    if(!ticket){
        requestDeviceRecreation();
        return MakeUnexpected(Failure{});
    }

    m_lastPresentationReceipt.reset();
    m_acquiredPresentationFrame = {};
    m_renderPasses.invalidateResources();
    m_swapChainFramebuffers.clear();

    m_renderPasses.backBufferResizing();
    return Move(*ticket);
}

b8 GraphicsRuntime::backBufferResized(){
    m_renderPasses.backBufferResized(m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight, m_deviceCreationParams.swapChainSampleCount);

    const u32 backBufferCount = getBackBufferCount();
    m_swapChainFramebuffers.clear();
    m_swapChainFramebuffers.reserve(backBufferCount);
    for(u32 index = 0u; index < backBufferCount; ++index){
        auto framebufferResult = getDevice().createFramebuffer(FramebufferDesc().addColorAttachment(getBackBuffer(index)));
        if(!framebufferResult){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("GraphicsRuntime: failed to rebuild swap-chain framebuffer {}"), index);
            m_swapChainFramebuffers.clear();
            m_renderPasses.invalidateResources();
            return false;
        }
        m_swapChainFramebuffers.push_back(Move(*framebufferResult));
    }

    if(!m_renderPasses.validateResources(m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight, m_deviceCreationParams.swapChainSampleCount)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("GraphicsRuntime: one or more render passes failed to validate resources after back buffer resize"));
        m_swapChainFramebuffers.clear();
        m_renderPasses.invalidateResources();
        return false;
    }
    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("GraphicsRuntime: Back buffer resized to {}x{}"), m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight);
    return true;
}

void GraphicsRuntime::displayScaleChanged(){
    notifyPointerScaleChanged();

    m_renderPasses.displayScaleChanged(m_dpiScaleFactorX, m_dpiScaleFactorY);
}

b8 GraphicsRuntime::resizeBackBuffer(const u32 width, const u32 height){
    auto transitionTicket = backBufferResizing();
    if(!transitionTicket)
        return false;

    m_swapChainState.backBufferWidth = width;
    m_swapChainState.backBufferHeight = height;
    if(!m_backend->commitSwapChainResize(Move(*transitionTicket))){
        requestDeviceRecreation();
        return false;
    }
    // The resize drain has completed. Retire command buffers holding the old
    // render targets before validating the replacement frame at its new size.
    auto& device = getDevice();
    device.runGarbageCollection();
    if(device.requiresRecreation()){
        requestDeviceRecreation();
        return false;
    }
    if(!backBufferResized()){
        requestDeviceRecreation();
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

