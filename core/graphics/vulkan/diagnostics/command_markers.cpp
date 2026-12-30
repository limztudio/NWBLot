// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>

#include <core/common/log.h>

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::beginMarker(const AStringView name){
#if defined(NWB_FINAL)
    if(!hasActiveGpuCrashMarkers())
        return;
#endif
    const CommandMarkerRecordingToken token = beginMarkerLease(name);
    if(!token.valid())
        return;
}

void CommandList::endMarker(){
    if(!publicCommandStateAccessible())
        return;
#if defined(NWB_FINAL)
    if(!hasActiveGpuCrashMarkers())
        return;
#endif
    if(m_markerStack.empty()){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Ignoring an unmatched command-list marker end"));
        return;
    }
    if(!validateCommandRecordingScope(FOUNDATION_TEXT("end command-list marker")))
        return;

    closeTopMarkerWithoutCallbacks();
}

void CommandList::abandonMarker()noexcept{
    if(!publicCommandStateAccessible() || m_markerStack.empty())
        return;

    closeTopMarkerWithoutCallbacks();
}

b8 CommandList::hasActiveGpuCrashMarkers()const noexcept{
    return m_device.isGpuCrashDiagnosticsEnabled() || m_device.isAmdBreadcrumbEnabled();
}


CommandMarkerRecordingToken CommandList::beginMarkerLease(const AStringView name){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("begin command-list marker");
    if(!validateCommandRecordingScope(s_OperationName))
        return {};

    const b8 useNvCheckpoint = m_device.isGpuCrashDiagnosticsEnabled();
    const b8 useAmdBreadcrumb = m_device.isAmdBreadcrumbEnabled();
    const b8 useGpuMarkers = useNvCheckpoint || useAmdBreadcrumb;
#if defined(NWB_FINAL)
    if(!useGpuMarkers)
        return {};
#endif

    if(m_nextMarkerSerial == Limit<u64>::s_Max){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("marker identity space is exhausted"));
        return {};
    }

    ++m_nextMarkerSerial;
    const CommandMarkerRecordingToken token{ .recordingLeaseSerial = m_recordingLeaseSerial, .nativeRecordingID = m_nativeRecordingID, .markerSerial = m_nextMarkerSerial, };
#if !defined(NWB_FINAL)
    const b8 useDebugUtils = m_context.extensions.extDebugUtils;
    if(!useDebugUtils && !useGpuMarkers){
        m_markerStack.push_back(MarkerStackEntry{ .token = token });
        return token;
    }

    Array<char, 128u> markerBuffer;
    Optional<GraphicsString> allocatedMarkerName;
    const char* markerName = "";
    if(useDebugUtils){
        if(name.size() < markerBuffer.size()){
            if(!name.empty())
                FOUNDATION_MEMCPY(markerBuffer.data(), markerBuffer.size(), name.data(), name.size());
            markerBuffer[name.size()] = '\0';
            markerName = markerBuffer.data();
        }
        else{
            allocatedMarkerName.emplace(name, m_context.objectArena);
            markerName = allocatedMarkerName->c_str();
        }
    }
#endif
    usize gpuCrashMarker = 0u;
    Device::AmdBreadcrumbWrite breadcrumb;
    b8 crashMarkerArmed = false;
    ScopeExit crashMarkerRollback([this, &crashMarkerArmed]()noexcept{
        if(crashMarkerArmed)
            m_gpuCrashMarkerTracker.popEvent();
    });
    if(useGpuMarkers){
        gpuCrashMarker = m_gpuCrashMarkerTracker.pushEvent(name);
        crashMarkerArmed = true;
        if(useAmdBreadcrumb){
            breadcrumb = m_device.reserveAmdBreadcrumb(m_creationDesc.physicalQueue, gpuCrashMarker);
            if(breadcrumb.valid)
                m_hostReadbackBarrierTracker.registerBuffer(breadcrumb.buffer);
        }
    }
#if !defined(NWB_FINAL)
    m_markerStack.push_back(MarkerStackEntry{ .token = token, .usesDebugUtils = useDebugUtils, .usesGpuMarkers = useGpuMarkers, });
#else
    m_markerStack.push_back(MarkerStackEntry{ .token = token, .usesGpuMarkers = useGpuMarkers, });
#endif
    crashMarkerRollback.release();

#if !defined(NWB_FINAL)
    if(useDebugUtils){
        auto label = VulkanDetail::MakeVkStruct<VkDebugUtilsLabelEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
        label.pLabelName = markerName;
        m_context.instanceDispatch.vkCmdBeginDebugUtilsLabelEXT(m_currentCmdBuf->m_cmdBuf, &label);
    }
#endif

    if(useGpuMarkers){
        if(useNvCheckpoint)
            m_context.deviceDispatch.vkCmdSetCheckpointNV(m_currentCmdBuf->m_cmdBuf, reinterpret_cast<const void*>(gpuCrashMarker));
        if(breadcrumb.valid)
            m_context.deviceDispatch.vkCmdWriteBufferMarkerAMD(m_currentCmdBuf->m_cmdBuf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, breadcrumb.buffer, breadcrumb.offset, breadcrumb.marker);
    }
    return token;
}

b8 CommandList::endMarkerLease(const CommandMarkerRecordingToken& token){
    if(!token.valid())
        return true;
    if(!publicCommandStateAccessible())
        return false;
    if(!markerLeaseMatchesTop(token)){
        invalidateCommandRecording();
        return false;
    }
    if(!validateCommandRecordingScope(FOUNDATION_TEXT("end owned command-list marker")))
        return false;

    closeTopMarkerWithoutCallbacks();
    return true;
}

void CommandList::abandonMarkerLease(const CommandMarkerRecordingToken& token)noexcept{
    if(!token.valid() || !publicCommandStateAccessible())
        return;
    if(!markerLeaseMatchesTop(token)){
        invalidateCommandRecording();
        return;
    }

    closeTopMarkerWithoutCallbacks();
}

b8 CommandList::markerLeaseMatchesTop(const CommandMarkerRecordingToken& token)const noexcept{
    if(m_markerStack.empty())
        return false;

    const CommandMarkerRecordingToken& current = m_markerStack.back().token;
    return
        token.recordingLeaseSerial == m_recordingLeaseSerial
        && token.nativeRecordingID == m_nativeRecordingID
        && current.recordingLeaseSerial == token.recordingLeaseSerial
        && current.nativeRecordingID == token.nativeRecordingID
        && current.markerSerial == token.markerSerial
    ;
}

void CommandList::closeTopMarkerWithoutCallbacks()noexcept{
    if(!publicCommandStateAccessible() || m_markerStack.empty())
        return;

    const MarkerStackEntry marker = m_markerStack.back();
#if !defined(NWB_FINAL)
    if(m_isRecording && m_currentCmdBuf && m_currentCmdBuf->m_cmdBuf != VK_NULL_HANDLE && marker.usesDebugUtils)
        m_context.instanceDispatch.vkCmdEndDebugUtilsLabelEXT(m_currentCmdBuf->m_cmdBuf);
#endif
    if(marker.usesGpuMarkers)
        m_gpuCrashMarkerTracker.popEvent();
    m_markerStack.pop_back();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

