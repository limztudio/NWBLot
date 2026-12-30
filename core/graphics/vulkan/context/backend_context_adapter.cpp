// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend_context.h"
#include "backend_context_capabilities.h"
#include "backend_context_detail.h"

#include <core/graphics/vulkan/presentation/swap_chain_surface_policy.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_backend_context_adapter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 SupportsInlineRayTracing(const VolkInstanceTable& dispatch, const VkPhysicalDevice device, const Span<const VkExtensionProperties> extensions)noexcept{
    if(
        !VulkanDetail::PhysicalDeviceCapabilities::HasExtension(extensions, VK_KHR_RAY_QUERY_EXTENSION_NAME)
        || !VulkanDetail::PhysicalDeviceCapabilities::HasExtension(extensions, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)
        || !VulkanDetail::PhysicalDeviceCapabilities::HasExtension(extensions, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME)
    )
        return false;

    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{};
    rayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{};
    acceleration.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    acceleration.pNext = &rayQuery;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &acceleration;
    dispatch.vkGetPhysicalDeviceFeatures2(device, &features);
    return rayQuery.rayQuery == VK_TRUE && acceleration.accelerationStructure == VK_TRUE;
}

struct DeviceSelection{
    VkPhysicalDevice device = VK_NULL_HANDLE;
    i32 graphicsQueueFamily = s_InvalidQueueFamilyIndex;
    i32 secondaryGraphicsQueueFamily = s_InvalidQueueFamilyIndex;
    i32 computeQueueFamily = s_InvalidQueueFamilyIndex;
    i32 asyncComputeQueueFamily = s_InvalidQueueFamilyIndex;
    i32 secondaryComputeQueueFamily = s_InvalidQueueFamilyIndex;
    i32 transferQueueFamily = s_InvalidQueueFamilyIndex;
    i32 secondaryTransferQueueFamily = s_InvalidQueueFamilyIndex;
    i32 presentQueueFamily = s_InvalidQueueFamilyIndex;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GraphicsVector<AdapterInfo>> BackendContext::enumerateAdapters(){
    GraphicsVector<AdapterInfo> adapters(m_arena);
    VkResult res = VK_SUCCESS;

    if(!m_vulkanInstance){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate adapters: instance is null"));
        return MakeUnexpected(Failure{});
    }

    uint32_t deviceCount = 0;
    res = m_instanceDispatch.vkEnumeratePhysicalDevices(m_vulkanInstance, &deviceCount, nullptr);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate adapter count. {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }

    if(deviceCount == 0){
        return adapters;
    }

    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_AdapterEnumerateArena);

    Vector<VkPhysicalDevice, Alloc::ScratchArena> devices(deviceCount, scratchArena);
    res = m_instanceDispatch.vkEnumeratePhysicalDevices(m_vulkanInstance, &deviceCount, devices.data());
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate adapters. {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }

    adapters.reserve(deviceCount);
    for(usize i = 0u; i < static_cast<usize>(deviceCount); ++i)
        adapters.emplace_back(m_arena);

    auto fillAdapterInfo = [&](usize i){
        AdapterInfo adapterInfo(m_arena);
        VulkanDetail::PopulateAdapterInfo(m_instanceDispatch, devices[i], adapterInfo);
        adapters[i] = Move(adapterInfo);
    };

    if(m_cpuScheduler.isParallelEnabled() && deviceCount >= s_ParallelAdapterThreshold){
        const auto parallelWork = m_cpuScheduler.parallelFor(static_cast<usize>(0), static_cast<usize>(deviceCount), fillAdapterInfo);
        if(!parallelWork){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: adapter enumeration rejected CPU work: {}"), static_cast<u32>(parallelWork.error()));
            return MakeUnexpected(Failure{});
        }
    }
    else{
        for(usize i = 0u; i < static_cast<usize>(deviceCount); ++i)
            fillAdapterInfo(i);
    }

    return adapters;
}

Expected<AdapterInfo> BackendContext::getSelectedAdapterInfo()const{
    if(!m_rhiDevice || !m_vulkanPhysicalDevice)
        return MakeUnexpected(Failure{});

    AdapterInfo adapter(m_arena);
    VulkanDetail::PopulateAdapterInfo(m_instanceDispatch, m_vulkanPhysicalDevice, adapter);
    return adapter;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BackendContext::pickPhysicalDevice(Alloc::ScratchArena& scratchArena){
    const Format::Enum requestedSdrFormat = VulkanDetail::GetBackBufferFormat(m_deviceParams);
    if(!m_deviceParams.headlessDevice && VulkanDetail::ConvertFormat(requestedSdrFormat) == VK_FORMAT_UNDEFINED){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Requested SDR swapchain format is unsupported"));
        return false;
    }
    const b8 hdr10Allowed = m_deviceParams.enableHDR10Output && m_hdr10ColorSpaceExtensionEnabled;
    VkExtent2D requestedExtent = { m_swapChainState.backBufferWidth, m_swapChainState.backBufferHeight };

    VkResult res = VK_SUCCESS;

    uint32_t deviceCount = 0;
    res = m_instanceDispatch.vkEnumeratePhysicalDevices(m_vulkanInstance, &deviceCount, nullptr);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate physical device count. {}"), ResultToString(res));
        return false;
    }

    if(deviceCount == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: No devices were found. Install a compatible hardware driver or software Vulkan ICD; software fallback requires an installed driver."));
        return false;
    }

    Vector<VkPhysicalDevice, Alloc::ScratchArena> devices(deviceCount, scratchArena);
    res = m_instanceDispatch.vkEnumeratePhysicalDevices(m_vulkanInstance, &deviceCount, devices.data());
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate physical devices. {}"), ResultToString(res));
        return false;
    }

    devices.resize(deviceCount);

    const i32 adapterIndex = m_deviceParams.adapterIndex;
    i32 firstDevice = 0;
    i32 lastDevice = static_cast<i32>(devices.size()) - 1;
    if(adapterIndex >= 0){
        if(adapterIndex > lastDevice){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: The specified physical device {} does not exist."), adapterIndex);
            return false;
        }
        firstDevice = adapterIndex;
        lastDevice = adapterIndex;
    }

    auto errorStream = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
    errorStream << "Cannot find a compatible hardware or software Vulkan device. Software fallback requires an installed Vulkan ICD with all required extensions, features, queues and presentation support.";

    using __hidden_backend_context_adapter::DeviceSelection;
    auto captureCurrentSelection = [this](VkPhysicalDevice device)noexcept{
        DeviceSelection selection;
        selection.device = device;
        selection.graphicsQueueFamily = m_graphicsQueueFamily;
        selection.secondaryGraphicsQueueFamily = m_secondaryGraphicsQueueFamily;
        selection.computeQueueFamily = m_computeQueueFamily;
        selection.asyncComputeQueueFamily = m_asyncComputeQueueFamily;
        selection.secondaryComputeQueueFamily = m_secondaryComputeQueueFamily;
        selection.transferQueueFamily = m_transferQueueFamily;
        selection.secondaryTransferQueueFamily = m_secondaryTransferQueueFamily;
        selection.presentQueueFamily = m_presentQueueFamily;
        return selection;
    };
    auto applySelection = [this](const DeviceSelection& selection)noexcept{
        m_vulkanPhysicalDevice = selection.device;
        m_graphicsQueueFamily = selection.graphicsQueueFamily;
        m_secondaryGraphicsQueueFamily = selection.secondaryGraphicsQueueFamily;
        m_computeQueueFamily = selection.computeQueueFamily;
        m_asyncComputeQueueFamily = selection.asyncComputeQueueFamily;
        m_secondaryComputeQueueFamily = selection.secondaryComputeQueueFamily;
        m_transferQueueFamily = selection.transferQueueFamily;
        m_secondaryTransferQueueFamily = selection.secondaryTransferQueueFamily;
        m_presentQueueFamily = selection.presentQueueFamily;
    };
    const b8 preferRayQuery = adapterIndex < 0 && m_deviceParams.hardwareRayTracingPolicy == HardwareRayTracingPolicy::Automatic;
    DeviceSelection rayQuerySelection;
    DeviceSelection discreteSelection;
    DeviceSelection hardwareFallbackSelection;
    DeviceSelection softwareFallbackSelection;

    for(i32 deviceIndex = firstDevice; deviceIndex <= lastDevice; ++deviceIndex){
        VkPhysicalDevice dev = devices[deviceIndex];
        VkPhysicalDeviceProperties prop;
        m_instanceDispatch.vkGetPhysicalDeviceProperties(dev, &prop);

        errorStream << "\n" << prop.deviceName << ":";
        if(prop.apiVersion < s_MinimumVersion){
            errorStream << "\n  - Vulkan API version is below 1.3";
            continue;
        }
        HashSet<AStringView, Alloc::ScratchArena, ExtensionNameHasher, ExtensionNameEqualTo> requiredExtensions(0, ExtensionNameHasher(), ExtensionNameEqualTo(), scratchArena);
        requiredExtensions.reserve(m_enabledExtensions.device.size());
        for(const auto& [name, _] : m_enabledExtensions.device)
            requiredExtensions.insert(AStringView(name));
        uint32_t extCount = 0;
        res = m_instanceDispatch.vkEnumerateDeviceExtensionProperties(dev, nullptr, &extCount, nullptr);
        if(res != VK_SUCCESS){
            errorStream << "\n  - failed to enumerate device extension count";
            continue;
        }
        Vector<VkExtensionProperties, Alloc::ScratchArena> deviceExtensions(extCount, scratchArena);
        res = m_instanceDispatch.vkEnumerateDeviceExtensionProperties(dev, nullptr, &extCount, deviceExtensions.data());
        if(res != VK_SUCCESS){
            errorStream << "\n  - failed to enumerate device extensions";
            continue;
        }
        for(const auto& ext : deviceExtensions)
            requiredExtensions.erase(AStringView(ext.extensionName, FOUNDATION_STRNLEN(ext.extensionName, VK_MAX_EXTENSION_NAME_SIZE)));

        b8 deviceIsGood = true;

        if(!requiredExtensions.empty()){
            for(const auto& ext : requiredExtensions)
                errorStream << "\n  - missing " << ext;
            deviceIsGood = false;
        }

        if(deviceIsGood){
            const VulkanDetail::PhysicalDeviceFeatureQueryOptions featureQueryOptions{
                .descriptorBufferExtensionAvailable = VulkanDetail::PhysicalDeviceCapabilities::HasExtension(deviceExtensions, VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME),
            };
            VulkanDetail::PhysicalDeviceFeatureSupport featureSupport;
            VulkanDetail::PhysicalDeviceCapabilities::QueryFeatureSupport(m_instanceDispatch, dev, featureQueryOptions, featureSupport);
            if(const AStringView missingFeature = VulkanDetail::PhysicalDeviceCapabilities::FindMissingFeature(featureSupport); !missingFeature.empty()){
                errorStream << "\n  - does not support required feature " << missingFeature;
                deviceIsGood = false;
            }
        }
        if(!findQueueFamilies(scratchArena, dev)){
            errorStream << "\n  - does not support the necessary queue types";
            deviceIsGood = false;
        }

        if(deviceIsGood && m_windowSurface){
            VkBool32 surfaceSupported = VK_FALSE;
            res = m_instanceDispatch.vkGetPhysicalDeviceSurfaceSupportKHR(dev, m_presentQueueFamily, m_windowSurface, &surfaceSupported);
            if(res != VK_SUCCESS){
                errorStream << "\n  - failed to query surface support";
                deviceIsGood = false;
            }
            else if(!surfaceSupported){
                errorStream << "\n  - does not support the window surface";
                deviceIsGood = false;
            }
            else{
                VkSurfaceCapabilitiesKHR surfaceCaps;
                res = m_instanceDispatch.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dev, m_windowSurface, &surfaceCaps);
                if(res != VK_SUCCESS){
                    errorStream << "\n  - failed to query surface capabilities";
                    continue;
                }

                uint32_t fmtCount = 0;
                res = m_instanceDispatch.vkGetPhysicalDeviceSurfaceFormatsKHR(dev, m_windowSurface, &fmtCount, nullptr);
                if(res != VK_SUCCESS){
                    errorStream << "\n  - failed to query surface format count";
                    continue;
                }
                Vector<VkSurfaceFormatKHR, Alloc::ScratchArena> surfaceFmts(fmtCount, scratchArena);
                res = m_instanceDispatch.vkGetPhysicalDeviceSurfaceFormatsKHR(dev, m_windowSurface, &fmtCount, surfaceFmts.data());
                if(res != VK_SUCCESS){
                    errorStream << "\n  - failed to query surface formats";
                    continue;
                }

                if(surfaceCaps.minImageCount > m_deviceParams.swapChainBufferCount || (surfaceCaps.maxImageCount < m_deviceParams.swapChainBufferCount && surfaceCaps.maxImageCount > 0)){
                    errorStream << "\n  - cannot support the requested swap chain image count";
                    deviceIsGood = false;
                }

                if(
                    surfaceCaps.minImageExtent.width > requestedExtent.width
                    || surfaceCaps.minImageExtent.height > requestedExtent.height
                    || surfaceCaps.maxImageExtent.width < requestedExtent.width
                    || surfaceCaps.maxImageExtent.height < requestedExtent.height
                ){
                    errorStream << "\n  - cannot support the requested swap chain size";
                    deviceIsGood = false;
                }

                if(!SwapChainSurfacePolicy::SelectFormat(surfaceFmts, requestedSdrFormat, hdr10Allowed)){
                    errorStream << "\n  - does not support HDR10 or the requested SDR swap chain format";
                    deviceIsGood = false;
                }
            }
        }

        if(!deviceIsGood)
            continue;

        const b8 cpu = prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
        const b8 discrete = prop.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        const b8 hasRayQuery = preferRayQuery && !cpu && __hidden_backend_context_adapter::SupportsInlineRayTracing(m_instanceDispatch, dev, deviceExtensions);
        if(discrete && (!preferRayQuery || hasRayQuery)){
            applySelection(captureCurrentSelection(dev));
            return true;
        }

        DeviceSelection& fallbackSelection = cpu ? softwareFallbackSelection : hasRayQuery ? rayQuerySelection : discrete ? discreteSelection : hardwareFallbackSelection;
        if(fallbackSelection.device == VK_NULL_HANDLE)
            fallbackSelection = captureCurrentSelection(dev);
    }

    if(rayQuerySelection.device != VK_NULL_HANDLE){
        applySelection(rayQuerySelection);
        return true;
    }

    if(discreteSelection.device != VK_NULL_HANDLE){
        applySelection(discreteSelection);
        return true;
    }

    if(hardwareFallbackSelection.device != VK_NULL_HANDLE){
        applySelection(hardwareFallbackSelection);
        return true;
    }

    if(softwareFallbackSelection.device != VK_NULL_HANDLE){
        applySelection(softwareFallbackSelection);
        VkPhysicalDeviceProperties properties{};
        m_instanceDispatch.vkGetPhysicalDeviceProperties(m_vulkanPhysicalDevice, &properties);
        if(adapterIndex >= 0)
            NWB_LOGGER_INFO(FOUNDATION_TEXT("Vulkan: Using explicitly selected software device '{}'. Rendering will run on the CPU."), ConvertString(properties.deviceName));
        else
            NWB_LOGGER_INFO(FOUNDATION_TEXT("Vulkan: No compatible hardware device found; falling back to software device '{}'. Rendering will run on the CPU."), ConvertString(properties.deviceName));
        return true;
    }

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: {}"), ConvertString(errorStream.str()));
    return false;
}

b8 BackendContext::findQueueFamilies(Alloc::ScratchArena& scratchArena, VkPhysicalDevice physicalDevice){
    uint32_t queueFamilyCount = 0;
    m_instanceDispatch.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, nullptr);

    Vector<VkQueueFamilyProperties, Alloc::ScratchArena> props(queueFamilyCount, scratchArena);
    m_instanceDispatch.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, props.data());

    m_graphicsQueueFamily = s_InvalidQueueFamilyIndex;
    m_secondaryGraphicsQueueFamily = s_InvalidQueueFamilyIndex;
    m_computeQueueFamily = s_InvalidQueueFamilyIndex;
    m_asyncComputeQueueFamily = s_InvalidQueueFamilyIndex;
    m_secondaryComputeQueueFamily = s_InvalidQueueFamilyIndex;
    m_transferQueueFamily = s_InvalidQueueFamilyIndex;
    m_secondaryTransferQueueFamily = s_InvalidQueueFamilyIndex;
    m_presentQueueFamily = s_InvalidQueueFamilyIndex;

    const VulkanDetail::RequiredQueueFamilySelection selection = VulkanDetail::PhysicalDeviceCapabilities::SelectQueueFamilies(props, m_deviceParams.enableAsyncComputeLane, m_deviceParams.enableTransferQueue);
    m_graphicsQueueFamily = selection.graphicsFamily;
    m_computeQueueFamily = selection.computeFamily;
    m_asyncComputeQueueFamily = selection.asyncComputeFamily;
    m_transferQueueFamily = selection.dedicatedTransferFamily;

    const b8 requirePresentQueue = !m_deviceParams.headlessDevice;
    const auto familySupportsPresent = [this, physicalDevice](const i32 familyIndex){
        if(familyIndex == s_InvalidQueueFamilyIndex || !m_windowSurface)
            return false;
        VkBool32 supported = VK_FALSE;
        const VkResult result = m_instanceDispatch.vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, static_cast<u32>(familyIndex), m_windowSurface, &supported);
        return result == VK_SUCCESS && supported == VK_TRUE;
    };
    if(requirePresentQueue){
        if(familySupportsPresent(m_graphicsQueueFamily))
            m_presentQueueFamily = m_graphicsQueueFamily;
        else{
            for(i32 familyIndex = 0; familyIndex < static_cast<i32>(props.size()); ++familyIndex){
                if(props[familyIndex].queueCount > 0u && familySupportsPresent(familyIndex)){
                    m_presentQueueFamily = familyIndex;
                    break;
                }
            }
        }
    }

    if(m_graphicsQueueFamily == s_InvalidQueueFamilyIndex || m_computeQueueFamily == s_InvalidQueueFamilyIndex || (m_presentQueueFamily == s_InvalidQueueFamilyIndex && requirePresentQueue))
        return false;

    if(m_deviceParams.enableSameClassMultiQueue && m_deviceParams.enableCrossFamilySameClassQueueRouting){
        for(i32 i = 0; i < static_cast<i32>(props.size()); ++i){
            const VkQueueFamilyProperties& queueFamily = props[i];
            if(m_secondaryGraphicsQueueFamily == s_InvalidQueueFamilyIndex && i != m_graphicsQueueFamily && queueFamily.queueCount > 0u && (queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT)){
                m_secondaryGraphicsQueueFamily = i;
            }
            if(
                m_secondaryComputeQueueFamily == s_InvalidQueueFamilyIndex
                && (m_asyncComputeQueueFamily != s_InvalidQueueFamilyIndex || m_computeQueueFamily != m_graphicsQueueFamily)
                && i != (m_asyncComputeQueueFamily != s_InvalidQueueFamilyIndex ? m_asyncComputeQueueFamily : m_computeQueueFamily)
                && queueFamily.queueCount > 0u
                && (queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT)
                && !(queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT)
            )
                m_secondaryComputeQueueFamily = i;
            if(
                m_secondaryTransferQueueFamily == s_InvalidQueueFamilyIndex
                && m_transferQueueFamily != s_InvalidQueueFamilyIndex
                && i != m_transferQueueFamily
                && queueFamily.queueCount > 0u
                && (queueFamily.queueFlags & VK_QUEUE_TRANSFER_BIT)
                && !(queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT)
                && !(queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT)
            )
                m_secondaryTransferQueueFamily = i;
        }
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

