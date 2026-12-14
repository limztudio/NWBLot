// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend_context.h"
#include "backend_context_capabilities.h"
#include "vulkan_queue_request_plan.h"
#include "optional_device_feature_policy.h"
#include "backend_context_detail.h"
#include "dispatch.h"
#include "device_detail.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u32 BackendContext::findNativeQueueIndex(const u32 familyIndex, const u32 queueIndex)const noexcept{
    for(usize nativeQueueIndex = 0u; nativeQueueIndex < m_nativeQueues.size(); ++nativeQueueIndex){
        const VulkanNativeQueueDesc& nativeQueue = m_nativeQueues[nativeQueueIndex];
        if(nativeQueue.familyIndex == familyIndex && nativeQueue.queueIndex == queueIndex)
            return static_cast<u32>(nativeQueueIndex);
    }
    return Limit<u32>::s_Max;
}


b8 BackendContext::createVulkanDevice(Alloc::ScratchArena& scratchArena){
    VkResult res = VK_SUCCESS;

    m_bufferDeviceAddressSupported = false;
    m_hostQueryResetFeatureEnabled = false;
    m_textureCompressionBcFeatureEnabled = false;
    m_textureCompressionAstcLdrFeatureEnabled = false;
    m_textureCompressionAstcHdrFeatureEnabled = false;
    m_independentBlendFeatureEnabled = false;
    m_fullDrawIndexUint32FeatureEnabled = false;
    m_multiDrawIndirectFeatureEnabled = false;
    m_drawIndirectFirstInstanceFeatureEnabled = false;
    m_meshShaderFeatureEnabled = false;
    m_accelerationStructureFeatureEnabled = false;
    m_rayTracingPipelineFeatureEnabled = false;
    m_rayTracingPipelineTraceRaysIndirectFeatureEnabled = false;
    m_rayQueryFeatureEnabled = false;
    m_opacityMicromapFeatureEnabled = false;
    m_clusterAccelerationStructureFeatureEnabled = false;
    m_rayTracingInvocationReorderFeatureEnabled = false;
    m_rayTracingInvocationReorderExtFeatureEnabled = false;
    m_cooperativeVectorFeatureEnabled = false;
    m_cooperativeVectorTrainingFeatureEnabled = false;
    m_subgroupSizeControlFeatureEnabled = false;
    m_computeFullSubgroupsFeatureEnabled = false;
    m_bufferFloat32AtomicAddEnabled = false;
    m_sharedFloat32AtomicAddEnabled = false;
    m_imageFloat32AtomicAddEnabled = false;
    m_bufferFloat32AtomicMinMaxEnabled = false;
    m_sharedFloat32AtomicMinMaxEnabled = false;
    m_imageFloat32AtomicMinMaxEnabled = false;
    m_enabledShaderFeatures = {};
    m_meshTaskShaderSupported = false;
    m_rayTracingSpheresSupported = false;
    m_rayTracingLinearSweptSpheresSupported = false;
    m_computeQueueEnabled = false;
    m_asyncComputeLaneEnabled = false;

    uint32_t extCount = 0;
    res = m_instanceDispatch.vkEnumerateDeviceExtensionProperties(m_vulkanPhysicalDevice, nullptr, &extCount, nullptr);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate device extension count. {}"), ResultToString(res));
        return false;
    }
    Vector<VkExtensionProperties, Alloc::ScratchArena> deviceExtensions(extCount, scratchArena);
    res = m_instanceDispatch.vkEnumerateDeviceExtensionProperties(m_vulkanPhysicalDevice, nullptr, &extCount, deviceExtensions.data());
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to enumerate device extensions. {}"), ResultToString(res));
        return false;
    }

    VkPhysicalDeviceProperties physicalDeviceProperties;
    m_instanceDispatch.vkGetPhysicalDeviceProperties(m_vulkanPhysicalDevice, &physicalDeviceProperties);

    const b8 swapchainEnabled = isDeviceExtensionEnabled(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    for(const auto& ext : deviceExtensions){
        const AStringView name(ext.extensionName, FOUNDATION_STRNLEN(ext.extensionName, VK_MAX_EXTENSION_NAME_SIZE));
        b8 enableExtension = false;
        DeviceExtensionFeature::Enum enabledFeature = DeviceExtensionFeature::None;

        auto optIt = m_optionalExtensions.device.find(name);
        if(optIt != m_optionalExtensions.device.end()){
            if(!swapchainEnabled && (name == VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME || name == VK_EXT_HDR_METADATA_EXTENSION_NAME))
                continue;
            enableExtension = true;
            enabledFeature = optIt.value();
        }

        if(!enableExtension && m_deviceParams.hardwareRayTracingPolicy == HardwareRayTracingPolicy::Automatic){
            auto rtIt = m_rayTracingExtensions.find(name);
            if(rtIt != m_rayTracingExtensions.end()){
                enableExtension = true;
                enabledFeature = rtIt.value();
            }
        }

        if(enableExtension){
            auto it = m_enabledExtensions.device.find(name);
            if(it != m_enabledExtensions.device.end()){
                if(it.value() == DeviceExtensionFeature::None && enabledFeature != DeviceExtensionFeature::None)
                    it.value() = enabledFeature;
            }
            else if(enabledFeature == DeviceExtensionFeature::RayQuery && VulkanDetail::OptionalDeviceFeaturePolicy::HasRayQueryTimeout(physicalDeviceProperties)){
                NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Vulkan: Skipping optional inline ray queries due to GPU timeouts on '{}' driver {}.")
                    , ConvertString(physicalDeviceProperties.deviceName)
                    , physicalDeviceProperties.driverVersion
                );
            }
            else
                m_enabledExtensions.device.emplace(GraphicsString(name, m_arena), enabledFeature);
        }
    }

    if(physicalDeviceProperties.apiVersion < s_MinimumVersion){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("Vulkan: Selected physical device API version {}.{}.{} is below minimum supported Vulkan {}.{}.{}.")
            , VK_API_VERSION_MAJOR(physicalDeviceProperties.apiVersion)
            , VK_API_VERSION_MINOR(physicalDeviceProperties.apiVersion)
            , VK_API_VERSION_PATCH(physicalDeviceProperties.apiVersion)
            , VK_API_VERSION_MAJOR(s_MinimumVersion)
            , VK_API_VERSION_MINOR(s_MinimumVersion)
            , VK_API_VERSION_PATCH(s_MinimumVersion)
        );
        return false;
    }

    const AStringView deviceName(physicalDeviceProperties.deviceName, FOUNDATION_STRNLEN(physicalDeviceProperties.deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE));
    m_rendererString = ConvertString(m_arena, deviceName);

    const b8 coopVecExtensionEnabled = isDeviceExtensionEnabled(VK_NV_COOPERATIVE_VECTOR_EXTENSION_NAME);
    const b8 atomicFloatExtensionEnabled = isDeviceExtensionEnabled(VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
    const b8 atomicFloat2ExtensionEnabled = isDeviceExtensionEnabled(VK_EXT_SHADER_ATOMIC_FLOAT_2_EXTENSION_NAME);

    const b8 diagnosticsConfigExtensionEnabled = isDeviceExtensionEnabled(VK_NV_DEVICE_DIAGNOSTICS_CONFIG_EXTENSION_NAME);
    const b8 aftermathRequested = m_deviceParams.enableGpuCrashDiagnostics && physicalDeviceProperties.vendorID == s_NvidiaVendorId;
    const b8 aftermathActive = aftermathRequested && Aftermath::Initialize();
    if(aftermathRequested && !aftermathActive)
        NWB_LOGGER_INFO(FOUNDATION_TEXT("Vulkan: NVIDIA Aftermath GPU crash dumps unavailable; using vendor-neutral GPU diagnostics only."));

    m_swapChainMutableFormatSupported = isDeviceExtensionEnabled(VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME);

    constexpr usize s_OptionalDeviceFeatureCount = static_cast<usize>(DeviceExtensionFeature::kCount);

    const VulkanDetail::PhysicalDeviceFeatureQueryOptions featureQueryOptions{
        .descriptorBufferExtensionAvailable = isDeviceExtensionEnabled(VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME),
    };
    VulkanDetail::PhysicalDeviceFeatureSupport featureSupport;
    VulkanDetail::PhysicalDeviceCapabilities::QueryFeatureSupport(m_instanceDispatch, m_vulkanPhysicalDevice, featureQueryOptions, featureSupport);
    if(const AStringView missingFeature = VulkanDetail::PhysicalDeviceCapabilities::FindMissingFeature(featureSupport); !missingFeature.empty()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Required device feature '{}' is not supported by the selected GPU."), ConvertString(missingFeature));
        return false;
    }

    const VkPhysicalDeviceFeatures& supportedCoreFeatures = featureSupport.features.features;
    const VkPhysicalDeviceVulkan11Features& supportedVulkan11Features = featureSupport.vulkan11;
    const VkPhysicalDeviceVulkan12Features& supportedVulkan12Features = featureSupport.vulkan12;
    const VkPhysicalDeviceVulkan13Features& supportedVulkan13Features = featureSupport.vulkan13;

    void* pNext = nullptr;
    auto optionalPhysicalDeviceFeatures = VulkanDetail::MakeVkStruct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);

    VulkanDetail::OptionalDeviceFeatureSet requestedOptionalFeatures = VulkanDetail::OptionalDeviceFeaturePolicy::MakeRequested();
    if(!m_deviceParams.enableNativeMeshShaders)
        requestedOptionalFeatures.meshShader.meshShader = VK_FALSE;
    VulkanDetail::OptionalDeviceFeatureSet supportedOptionalFeatures;
    supportedOptionalFeatures.descriptorBuffer.descriptorBuffer = featureSupport.descriptorBuffer.descriptorBuffer;

    VkPhysicalDeviceCooperativeVectorFeaturesNV cooperativeVectorFeatures = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceCooperativeVectorFeaturesNV>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_VECTOR_FEATURES_NV);
    if(coopVecExtensionEnabled)
        VulkanDetail::AppendFeatureStruct(pNext, cooperativeVectorFeatures);

    VkPhysicalDeviceShaderAtomicFloatFeaturesEXT shaderAtomicFloatFeatures = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceShaderAtomicFloatFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT);
    if(atomicFloatExtensionEnabled)
        VulkanDetail::AppendFeatureStruct(pNext, shaderAtomicFloatFeatures);

    VkPhysicalDeviceShaderAtomicFloat2FeaturesEXT shaderAtomicFloat2Features = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceShaderAtomicFloat2FeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_2_FEATURES_EXT);
    if(atomicFloat2ExtensionEnabled)
        VulkanDetail::AppendFeatureStruct(pNext, shaderAtomicFloat2Features);

    Array<b8, s_OptionalDeviceFeatureCount> queriedOptionalFeatures = {};
    for(const auto& [_, feature] : m_enabledExtensions.device){
        if(feature == DeviceExtensionFeature::DescriptorBuffer)
            continue;
        VulkanDetail::OptionalDeviceFeaturePolicy::AppendFeature(feature, pNext, supportedOptionalFeatures, queriedOptionalFeatures);
    }

    optionalPhysicalDeviceFeatures.pNext = pNext;
    m_instanceDispatch.vkGetPhysicalDeviceFeatures2(m_vulkanPhysicalDevice, &optionalPhysicalDeviceFeatures);

    Vector<VulkanDetail::ScratchString, Alloc::ScratchArena> unsupportedFeatureExtensions(scratchArena);
    unsupportedFeatureExtensions.reserve(m_enabledExtensions.device.size());
    ScopeExit retireUnsupportedFeatureExtensions([&unsupportedFeatureExtensions]()noexcept{
        while(!unsupportedFeatureExtensions.empty())
            unsupportedFeatureExtensions.pop_back();
    });
    for(const auto& [name, feature] : m_enabledExtensions.device){
        if(feature == DeviceExtensionFeature::None)
            continue;
        if(VulkanDetail::OptionalDeviceFeaturePolicy::SupportsRequested(requestedOptionalFeatures, supportedOptionalFeatures, feature))
            continue;
        unsupportedFeatureExtensions.emplace_back(AStringView(name), scratchArena);
    }

    for(const auto& name : unsupportedFeatureExtensions){
        const auto extensionIt = m_enabledExtensions.device.find(AStringView(name));
        if(extensionIt != m_enabledExtensions.device.end() && extensionIt.value() == DeviceExtensionFeature::DescriptorBuffer){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Required device extension '{}' lacks the descriptorBuffer feature."), ConvertString(name));
            return false;
        }
        NWB_LOGGER_INFO(FOUNDATION_TEXT("Vulkan: Disabling device extension '{}' because the selected GPU does not support its required feature set."), ConvertString(name));
        m_enabledExtensions.device.erase(AStringView(name));
    }

    {
        constexpr AStringView s_MeshShaderExtensionName = VK_EXT_MESH_SHADER_EXTENSION_NAME;
        const auto meshShaderIt = m_enabledExtensions.device.find(s_MeshShaderExtensionName);
        if(meshShaderIt != m_enabledExtensions.device.end() && physicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU){
            NWB_LOGGER_INFO(FOUNDATION_TEXT("Vulkan: Disabling device extension '{}' on CPU Vulkan device '{}' so native mesh-shader support is not reported.")
                , ConvertString(s_MeshShaderExtensionName)
                , ConvertString(physicalDeviceProperties.deviceName)
            );
            m_enabledExtensions.device.erase(s_MeshShaderExtensionName);
        }
    }

    const b8 textureCompressionAstcHdrFeatureEnabled = supportedVulkan13Features.textureCompressionASTC_HDR == VK_TRUE;

    {
        auto ss = VulkanDetail::ScratchStringStream(s_FileOpenWrite, scratchArena);
        ss << "Vulkan: Enabled device extensions:";
        for(const auto& [name, _] : m_enabledExtensions.device)
            ss << "\n    " << name;
        NWB_LOGGER_INFO(ConvertString(ss.str()));
    }

    m_independentBlendFeatureEnabled = true;
    m_fullDrawIndexUint32FeatureEnabled = true;
    m_multiDrawIndirectFeatureEnabled = true;
    m_drawIndirectFirstInstanceFeatureEnabled = true;
    VulkanDetail::OptionalDeviceFeaturePolicy::FinalizeEnablement(requestedOptionalFeatures, supportedOptionalFeatures);
    if(!m_deviceParams.enableNativeMeshShaders)
        requestedOptionalFeatures.meshShader.taskShader = VK_FALSE;
    m_meshShaderFeatureEnabled = m_deviceParams.enableNativeMeshShaders && isDeviceExtensionEnabled(VK_EXT_MESH_SHADER_EXTENSION_NAME) && requestedOptionalFeatures.meshShader.meshShader == VK_TRUE;
    m_accelerationStructureFeatureEnabled = isDeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && requestedOptionalFeatures.accelerationStructure.accelerationStructure == VK_TRUE;
    m_rayTracingPipelineFeatureEnabled = isDeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME) && requestedOptionalFeatures.rayTracingPipeline.rayTracingPipeline == VK_TRUE;
    m_rayTracingPipelineTraceRaysIndirectFeatureEnabled = m_rayTracingPipelineFeatureEnabled && requestedOptionalFeatures.rayTracingPipeline.rayTracingPipelineTraceRaysIndirect == VK_TRUE;
    m_rayQueryFeatureEnabled = isDeviceExtensionEnabled(VK_KHR_RAY_QUERY_EXTENSION_NAME) && requestedOptionalFeatures.rayQuery.rayQuery == VK_TRUE;
    m_opacityMicromapFeatureEnabled = isDeviceExtensionEnabled(VK_EXT_OPACITY_MICROMAP_EXTENSION_NAME) && requestedOptionalFeatures.opacityMicromap.micromap == VK_TRUE;
    m_clusterAccelerationStructureFeatureEnabled = isDeviceExtensionEnabled(VK_NV_CLUSTER_ACCELERATION_STRUCTURE_EXTENSION_NAME) && requestedOptionalFeatures.clusterAccelerationStructure.clusterAccelerationStructure == VK_TRUE;
    m_rayTracingInvocationReorderFeatureEnabled = isDeviceExtensionEnabled(VK_NV_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME) && requestedOptionalFeatures.rayTracingInvocationReorder.rayTracingInvocationReorder == VK_TRUE;
    m_rayTracingInvocationReorderExtFeatureEnabled = isDeviceExtensionEnabled(VK_EXT_RAY_TRACING_INVOCATION_REORDER_EXTENSION_NAME) && requestedOptionalFeatures.rayTracingInvocationReorderExt.rayTracingInvocationReorder == VK_TRUE;
    m_meshTaskShaderSupported = m_meshShaderFeatureEnabled && requestedOptionalFeatures.meshShader.taskShader == VK_TRUE;
    m_rayTracingSpheresSupported = isDeviceExtensionEnabled(VK_NV_RAY_TRACING_LINEAR_SWEPT_SPHERES_EXTENSION_NAME) && requestedOptionalFeatures.rayTracingLinearSweptSpheres.spheres == VK_TRUE;
    m_rayTracingLinearSweptSpheresSupported = isDeviceExtensionEnabled(VK_NV_RAY_TRACING_LINEAR_SWEPT_SPHERES_EXTENSION_NAME) && requestedOptionalFeatures.rayTracingLinearSweptSpheres.linearSweptSpheres == VK_TRUE;

    uint32_t physicalQueueFamilyCount = 0u;
    m_instanceDispatch.vkGetPhysicalDeviceQueueFamilyProperties(m_vulkanPhysicalDevice, &physicalQueueFamilyCount, nullptr);
    Vector<VkQueueFamilyProperties, Alloc::ScratchArena> physicalQueueFamilies(physicalQueueFamilyCount, scratchArena);
    m_instanceDispatch.vkGetPhysicalDeviceQueueFamilyProperties(m_vulkanPhysicalDevice, &physicalQueueFamilyCount, physicalQueueFamilies.data());
    const b8 createCrossFamilySecondaryGraphicsQueue =
        m_deviceParams.enableSameClassMultiQueue
        && m_deviceParams.enableCrossFamilySameClassQueueRouting
        && m_secondaryGraphicsQueueFamily != s_InvalidQueueFamilyIndex
        && m_secondaryGraphicsQueueFamily != m_graphicsQueueFamily
        && static_cast<usize>(m_secondaryGraphicsQueueFamily) < physicalQueueFamilies.size()
        && physicalQueueFamilies[static_cast<usize>(m_secondaryGraphicsQueueFamily)].queueCount > s_GraphicsQueueIndex
    ;
    const i32 schedulerComputeQueueFamily = m_asyncComputeQueueFamily != s_InvalidQueueFamilyIndex ? m_asyncComputeQueueFamily : m_computeQueueFamily;
    const b8 createComputeQueue = schedulerComputeQueueFamily != s_InvalidQueueFamilyIndex && schedulerComputeQueueFamily != m_graphicsQueueFamily;
    const b8 createCrossFamilySecondaryComputeQueue =
        createComputeQueue
        && m_deviceParams.enableSameClassMultiQueue
        && m_deviceParams.enableCrossFamilySameClassQueueRouting
        && m_secondaryComputeQueueFamily != s_InvalidQueueFamilyIndex
        && m_secondaryComputeQueueFamily != schedulerComputeQueueFamily
        && static_cast<usize>(m_secondaryComputeQueueFamily) < physicalQueueFamilies.size()
        && physicalQueueFamilies[static_cast<usize>(m_secondaryComputeQueueFamily)].queueCount > s_ComputeQueueIndex
    ;
    const i32 secondaryComputeQueueFamily = createCrossFamilySecondaryComputeQueue ? m_secondaryComputeQueueFamily : s_InvalidQueueFamilyIndex;
    const b8 createDedicatedTransferQueue = m_deviceParams.enableTransferQueue && m_transferQueueFamily != s_InvalidQueueFamilyIndex && m_transferQueueFamily != m_graphicsQueueFamily && m_transferQueueFamily != m_computeQueueFamily;
    const b8 createCrossFamilySecondaryTransferQueue =
        createDedicatedTransferQueue
        && m_deviceParams.enableSameClassMultiQueue
        && m_deviceParams.enableCrossFamilySameClassQueueRouting
        && m_secondaryTransferQueueFamily != s_InvalidQueueFamilyIndex
        && m_secondaryTransferQueueFamily != m_transferQueueFamily
        && static_cast<usize>(m_secondaryTransferQueueFamily) < physicalQueueFamilies.size()
        && physicalQueueFamilies[static_cast<usize>(m_secondaryTransferQueueFamily)].queueCount > s_TransferQueueIndex
    ;
    const i32 secondaryTransferQueueFamily = createCrossFamilySecondaryTransferQueue ? m_secondaryTransferQueueFamily : s_InvalidQueueFamilyIndex;

    const VulkanQueueRequestPlan::Input queuePlanInput{
        .deviceParams = m_deviceParams,
        .physicalQueueFamilies = physicalQueueFamilies,
        .graphicsQueueFamily = m_graphicsQueueFamily,
        .secondaryGraphicsQueueFamily = m_secondaryGraphicsQueueFamily,
        .presentQueueFamily = m_presentQueueFamily,
        .schedulerComputeQueueFamily = schedulerComputeQueueFamily,
        .secondaryComputeQueueFamily = secondaryComputeQueueFamily,
        .transferQueueFamily = m_transferQueueFamily,
        .secondaryTransferQueueFamily = secondaryTransferQueueFamily,
        .createCrossFamilySecondaryGraphicsQueue = createCrossFamilySecondaryGraphicsQueue,
        .createComputeQueue = createComputeQueue,
        .createCrossFamilySecondaryComputeQueue = createCrossFamilySecondaryComputeQueue,
        .createDedicatedTransferQueue = createDedicatedTransferQueue,
        .createCrossFamilySecondaryTransferQueue = createCrossFamilySecondaryTransferQueue,
    };
    const VulkanQueueRequestPlan queuePlan(scratchArena, queuePlanInput);
    using SameClassQueueRequest = VulkanQueueRequestPlan::SameClassQueueRequest;
    const auto& sameClassQueueRequests = queuePlan.sameClassQueueRequests();
    const auto& queueDesc = queuePlan.queueDescriptions();

    VkPhysicalDeviceVulkan13Features vulkan13features = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    vulkan13features.synchronization2 = supportedVulkan13Features.synchronization2;
    vulkan13features.maintenance4 = supportedVulkan13Features.maintenance4;
    vulkan13features.dynamicRendering = supportedVulkan13Features.dynamicRendering;
    vulkan13features.textureCompressionASTC_HDR = supportedVulkan13Features.textureCompressionASTC_HDR;
    vulkan13features.subgroupSizeControl = supportedVulkan13Features.subgroupSizeControl;
    vulkan13features.computeFullSubgroups = supportedVulkan13Features.computeFullSubgroups;
    m_subgroupSizeControlFeatureEnabled = vulkan13features.subgroupSizeControl == VK_TRUE;
    m_computeFullSubgroupsFeatureEnabled = vulkan13features.computeFullSubgroups == VK_TRUE;

    pNext = nullptr;
    Array<b8, s_OptionalDeviceFeatureCount> enabledOptionalFeatures = {};
    for(const auto& [_, feature] : m_enabledExtensions.device)
        VulkanDetail::OptionalDeviceFeaturePolicy::AppendFeature(feature, pNext, requestedOptionalFeatures, enabledOptionalFeatures);

    if(coopVecExtensionEnabled && cooperativeVectorFeatures.cooperativeVector)
        VulkanDetail::AppendFeatureStruct(pNext, cooperativeVectorFeatures);

    const b8 hasBufferFloat32AtomicAdd = atomicFloatExtensionEnabled && shaderAtomicFloatFeatures.shaderBufferFloat32AtomicAdd == VK_TRUE;
    const b8 hasSharedFloat32AtomicAdd = atomicFloatExtensionEnabled && shaderAtomicFloatFeatures.shaderSharedFloat32AtomicAdd == VK_TRUE;
    const b8 hasImageFloat32AtomicAdd = atomicFloatExtensionEnabled && shaderAtomicFloatFeatures.shaderImageFloat32AtomicAdd == VK_TRUE;
    const b8 hasAtomicFloatAddSupport = hasBufferFloat32AtomicAdd || hasSharedFloat32AtomicAdd || hasImageFloat32AtomicAdd;
    if(hasAtomicFloatAddSupport){
        shaderAtomicFloatFeatures.pNext = nullptr;
        VulkanDetail::AppendFeatureStruct(pNext, shaderAtomicFloatFeatures);
    }

    const b8 hasBufferFloat32AtomicMinMax = atomicFloat2ExtensionEnabled && shaderAtomicFloat2Features.shaderBufferFloat32AtomicMinMax == VK_TRUE;
    const b8 hasSharedFloat32AtomicMinMax = atomicFloat2ExtensionEnabled && shaderAtomicFloat2Features.shaderSharedFloat32AtomicMinMax == VK_TRUE;
    const b8 hasImageFloat32AtomicMinMax = atomicFloat2ExtensionEnabled && shaderAtomicFloat2Features.shaderImageFloat32AtomicMinMax == VK_TRUE;
    const b8 hasAtomicFloat2MinMaxSupport = hasBufferFloat32AtomicMinMax || hasSharedFloat32AtomicMinMax || hasImageFloat32AtomicMinMax;
    if(hasAtomicFloat2MinMaxSupport){
        shaderAtomicFloat2Features.pNext = nullptr;
        VulkanDetail::AppendFeatureStruct(pNext, shaderAtomicFloat2Features);
    }

    m_cooperativeVectorFeatureEnabled = coopVecExtensionEnabled && cooperativeVectorFeatures.cooperativeVector == VK_TRUE;
    m_cooperativeVectorTrainingFeatureEnabled = m_cooperativeVectorFeatureEnabled && cooperativeVectorFeatures.cooperativeVectorTraining == VK_TRUE;
    m_bufferFloat32AtomicAddEnabled = hasBufferFloat32AtomicAdd;
    m_sharedFloat32AtomicAddEnabled = hasSharedFloat32AtomicAdd;
    m_imageFloat32AtomicAddEnabled = hasImageFloat32AtomicAdd;
    m_bufferFloat32AtomicMinMaxEnabled = hasBufferFloat32AtomicMinMax;
    m_sharedFloat32AtomicMinMaxEnabled = hasSharedFloat32AtomicMinMax;
    m_imageFloat32AtomicMinMaxEnabled = hasImageFloat32AtomicMinMax;

    VulkanDetail::AppendFeatureStruct(pNext, vulkan13features);

    VkPhysicalDeviceDiagnosticsConfigFeaturesNV diagnosticsConfigFeatures = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceDiagnosticsConfigFeaturesNV>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DIAGNOSTICS_CONFIG_FEATURES_NV);
    VkDeviceDiagnosticsConfigCreateInfoNV diagnosticsConfigCreateInfo = VulkanDetail::MakeVkStruct<VkDeviceDiagnosticsConfigCreateInfoNV>(VK_STRUCTURE_TYPE_DEVICE_DIAGNOSTICS_CONFIG_CREATE_INFO_NV);
    if(aftermathActive && diagnosticsConfigExtensionEnabled){
        diagnosticsConfigFeatures.diagnosticsConfig = VK_TRUE;
        VulkanDetail::AppendFeatureStruct(pNext, diagnosticsConfigFeatures);

        diagnosticsConfigCreateInfo.flags =
            VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_DEBUG_INFO_BIT_NV
            | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_RESOURCE_TRACKING_BIT_NV
            | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_AUTOMATIC_CHECKPOINTS_BIT_NV
            | VK_DEVICE_DIAGNOSTICS_CONFIG_ENABLE_SHADER_ERROR_REPORTING_BIT_NV
        ;
        VulkanDetail::AppendFeatureStruct(pNext, diagnosticsConfigCreateInfo);
    }

    VkPhysicalDeviceFeatures coreDeviceFeatures = {};
    coreDeviceFeatures.shaderImageGatherExtended = supportedCoreFeatures.shaderImageGatherExtended;
    coreDeviceFeatures.samplerAnisotropy = supportedCoreFeatures.samplerAnisotropy;
    coreDeviceFeatures.tessellationShader = supportedCoreFeatures.tessellationShader;
    coreDeviceFeatures.textureCompressionBC = supportedCoreFeatures.textureCompressionBC;
    coreDeviceFeatures.textureCompressionASTC_LDR = supportedCoreFeatures.textureCompressionASTC_LDR;
    coreDeviceFeatures.geometryShader = supportedCoreFeatures.geometryShader;
    coreDeviceFeatures.imageCubeArray = supportedCoreFeatures.imageCubeArray;
    coreDeviceFeatures.shaderInt16 = supportedCoreFeatures.shaderInt16;
    coreDeviceFeatures.depthClamp = supportedCoreFeatures.depthClamp;
    coreDeviceFeatures.fillModeNonSolid = supportedCoreFeatures.fillModeNonSolid;
    coreDeviceFeatures.fragmentStoresAndAtomics = supportedCoreFeatures.fragmentStoresAndAtomics;
    coreDeviceFeatures.dualSrcBlend = supportedCoreFeatures.dualSrcBlend;
    coreDeviceFeatures.independentBlend = VK_TRUE;
    coreDeviceFeatures.vertexPipelineStoresAndAtomics = supportedCoreFeatures.vertexPipelineStoresAndAtomics;
    coreDeviceFeatures.shaderInt64 = supportedCoreFeatures.shaderInt64;
    coreDeviceFeatures.shaderFloat64 = supportedCoreFeatures.shaderFloat64;
    coreDeviceFeatures.shaderStorageImageWriteWithoutFormat = supportedCoreFeatures.shaderStorageImageWriteWithoutFormat;
    coreDeviceFeatures.shaderStorageImageReadWithoutFormat = supportedCoreFeatures.shaderStorageImageReadWithoutFormat;
    coreDeviceFeatures.fullDrawIndexUint32 = supportedCoreFeatures.fullDrawIndexUint32;
    coreDeviceFeatures.multiDrawIndirect = supportedCoreFeatures.multiDrawIndirect;
    coreDeviceFeatures.drawIndirectFirstInstance = supportedCoreFeatures.drawIndirectFirstInstance;

    VkPhysicalDeviceVulkan11Features vulkan11features = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceVulkan11Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
    vulkan11features.storageBuffer16BitAccess = supportedVulkan11Features.storageBuffer16BitAccess;
    vulkan11features.uniformAndStorageBuffer16BitAccess = supportedVulkan11Features.uniformAndStorageBuffer16BitAccess;
    vulkan11features.storagePushConstant16 = supportedVulkan11Features.storagePushConstant16;
    vulkan11features.shaderDrawParameters = supportedVulkan11Features.shaderDrawParameters;
    vulkan11features.pNext = pNext;

    VkPhysicalDeviceVulkan12Features vulkan12features = VulkanDetail::MakeVkFeatureStruct<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    vulkan12features.descriptorIndexing = supportedVulkan12Features.descriptorIndexing;
    vulkan12features.runtimeDescriptorArray = supportedVulkan12Features.runtimeDescriptorArray;
    vulkan12features.timelineSemaphore = supportedVulkan12Features.timelineSemaphore;
    vulkan12features.shaderFloat16 = supportedVulkan12Features.shaderFloat16;
    vulkan12features.shaderSampledImageArrayNonUniformIndexing = supportedVulkan12Features.shaderSampledImageArrayNonUniformIndexing;
    vulkan12features.shaderStorageBufferArrayNonUniformIndexing = supportedVulkan12Features.shaderStorageBufferArrayNonUniformIndexing;
    vulkan12features.bufferDeviceAddress = supportedVulkan12Features.bufferDeviceAddress;
    vulkan12features.shaderSubgroupExtendedTypes = supportedVulkan12Features.shaderSubgroupExtendedTypes;
    vulkan12features.scalarBlockLayout = supportedVulkan12Features.scalarBlockLayout;
    vulkan12features.hostQueryReset = supportedVulkan12Features.hostQueryReset;
    vulkan12features.samplerFilterMinmax = supportedVulkan12Features.samplerFilterMinmax;
    vulkan12features.vulkanMemoryModel = supportedVulkan12Features.vulkanMemoryModel;
    vulkan12features.vulkanMemoryModelDeviceScope = supportedVulkan12Features.vulkanMemoryModelDeviceScope;
    vulkan12features.storageBuffer8BitAccess = supportedVulkan12Features.storageBuffer8BitAccess;
    vulkan12features.uniformAndStorageBuffer8BitAccess = supportedVulkan12Features.uniformAndStorageBuffer8BitAccess;
    vulkan12features.storagePushConstant8 = supportedVulkan12Features.storagePushConstant8;
    vulkan12features.shaderInt8 = supportedVulkan12Features.shaderInt8;
    vulkan12features.pNext = &vulkan11features;

    m_enabledShaderFeatures.shaderFloat64 = coreDeviceFeatures.shaderFloat64 == VK_TRUE;
    m_enabledShaderFeatures.shaderInt8 = vulkan12features.shaderInt8 == VK_TRUE;
    m_enabledShaderFeatures.storageBuffer8BitAccess = vulkan12features.storageBuffer8BitAccess == VK_TRUE;
    m_enabledShaderFeatures.uniformAndStorageBuffer8BitAccess = vulkan12features.uniformAndStorageBuffer8BitAccess == VK_TRUE;
    m_enabledShaderFeatures.uniformAndStorageBuffer16BitAccess = vulkan11features.uniformAndStorageBuffer16BitAccess == VK_TRUE;
    m_enabledShaderFeatures.storagePushConstant8 = vulkan12features.storagePushConstant8 == VK_TRUE;
    m_enabledShaderFeatures.storagePushConstant16 = vulkan11features.storagePushConstant16 == VK_TRUE;

    Vector<const char*, Alloc::ScratchArena> extVec(scratchArena);
    extVec.reserve(m_enabledExtensions.device.size());
    for(const auto& extension : m_enabledExtensions.device)
        extVec.push_back(extension.first.c_str());

    VkDeviceCreateInfo deviceCreateInfo = {};
    deviceCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceCreateInfo.pQueueCreateInfos = queueDesc.data();
    deviceCreateInfo.queueCreateInfoCount = static_cast<uint32_t>(queueDesc.size());
    deviceCreateInfo.pEnabledFeatures = &coreDeviceFeatures;
    deviceCreateInfo.enabledExtensionCount = static_cast<uint32_t>(extVec.size());
    deviceCreateInfo.ppEnabledExtensionNames = extVec.data();
    deviceCreateInfo.enabledLayerCount = 0;
    deviceCreateInfo.ppEnabledLayerNames = nullptr;
    deviceCreateInfo.pNext = &vulkan12features;

    res = m_instanceDispatch.vkCreateDevice(m_vulkanPhysicalDevice, &deviceCreateInfo, nullptr, &m_vulkanDevice);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create logical device. {}"), ResultToString(res));
        return false;
    }

    VulkanDetail::LoadVolkDeviceDispatch(m_instanceDispatch, m_deviceDispatch, m_vulkanInstance, m_vulkanDevice);

    usize nativeQueueCount = 0u;
    for(const VkDeviceQueueCreateInfo& queueInfo : queueDesc)
        nativeQueueCount += queueInfo.queueCount;
    m_nativeQueues.clear();
    m_nativeQueues.reserve(nativeQueueCount);
    for(const VkDeviceQueueCreateInfo& queueInfo : queueDesc){
        for(u32 nativeQueueOffset = 0u; nativeQueueOffset < queueInfo.queueCount; ++nativeQueueOffset){
            VkQueue queue = VK_NULL_HANDLE;
            m_deviceDispatch.vkGetDeviceQueue(m_vulkanDevice, queueInfo.queueFamilyIndex, nativeQueueOffset, &queue);
            if(queue == VK_NULL_HANDLE){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Created native queue could not be retrieved."));
                return false;
            }
            m_nativeQueues.push_back(VulkanNativeQueueDesc{ .queue = queue, .familyIndex = queueInfo.queueFamilyIndex, .queueIndex = nativeQueueOffset, });
        }
    }

    m_sameClassGraphicsQueueEnabled = false;
    m_secondaryGraphicsQueueFamily = s_InvalidQueueFamilyIndex;
    m_sameClassQueues.clear();
    m_sameClassQueues.reserve(sameClassQueueRequests.size());
    m_sameClassComputeQueueEnabled = false;
    m_secondaryComputeQueueFamily = s_InvalidQueueFamilyIndex;
    m_sameClassTransferQueueEnabled = false;
    m_secondaryTransferQueueFamily = s_InvalidQueueFamilyIndex;
    m_presentNativeQueueIndex = Limit<u32>::s_Max;
    if(
        findNativeQueueIndex(static_cast<u32>(m_graphicsQueueFamily), s_GraphicsQueueIndex) == Limit<u32>::s_Max
        || (createComputeQueue && findNativeQueueIndex(static_cast<u32>(schedulerComputeQueueFamily), s_ComputeQueueIndex) == Limit<u32>::s_Max)
        || (createDedicatedTransferQueue && findNativeQueueIndex(static_cast<u32>(m_transferQueueFamily), s_TransferQueueIndex) == Limit<u32>::s_Max)
    ){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Required scheduler queue is absent from the canonical native registry."));
        return false;
    }
    if(!m_deviceParams.headlessDevice){
        m_presentNativeQueueIndex = findNativeQueueIndex(static_cast<u32>(m_presentQueueFamily), s_PresentQueueIndex);
        if(m_presentNativeQueueIndex == Limit<u32>::s_Max){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Present queue is absent from the canonical native registry."));
            return false;
        }
    }

    const auto capabilitiesForSameClassQueue = [&physicalQueueFamilies](const i32 queueFamily)noexcept(!FOUNDATION_OCCUR_ASSERT){
        if(queueFamily == s_InvalidQueueFamilyIndex || static_cast<usize>(queueFamily) >= physicalQueueFamilies.size()){
            FOUNDATION_ASSERT(false);
            return GpuQueueCapability::None;
        }
        return VulkanDetail::QueueCapabilitiesForQueueFlags(physicalQueueFamilies[static_cast<usize>(queueFamily)].queueFlags);
    };
    const auto registerSameClassQueues = [this, &sameClassQueueRequests, &capabilitiesForSameClassQueue, &physicalQueueFamilies](const CommandQueue::Enum queueClass, b8& sameClassQueueEnabled, i32& secondaryQueueFamily){
        for(const SameClassQueueRequest& request : sameClassQueueRequests){
            if(request.queueClass != queueClass)
                continue;

            const u32 nativeQueueIndex = findNativeQueueIndex(static_cast<u32>(request.family), request.queueIndex);
            if(nativeQueueIndex == Limit<u32>::s_Max){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Same-class queue is absent from the canonical native registry."));
                return false;
            }

            m_sameClassQueues.push_back(VulkanPhysicalQueueDesc{
                .nativeQueueIndex = nativeQueueIndex,
                .timestampValidBits = physicalQueueFamilies[static_cast<usize>(request.family)].timestampValidBits,
                .queueClass = queueClass,
                .capabilities = capabilitiesForSameClassQueue(request.family),
                .dedicated = queueClass != CommandQueue::Graphics,
                .primaryForClass = false,
            });
            if(!sameClassQueueEnabled){
                secondaryQueueFamily = request.family;
                sameClassQueueEnabled = true;
            }
        }
        return true;
    };
    if(
        !registerSameClassQueues(CommandQueue::Graphics, m_sameClassGraphicsQueueEnabled, m_secondaryGraphicsQueueFamily)
        || !registerSameClassQueues(CommandQueue::Compute, m_sameClassComputeQueueEnabled, m_secondaryComputeQueueFamily)
        || !registerSameClassQueues(CommandQueue::Transfer, m_sameClassTransferQueueEnabled, m_secondaryTransferQueueFamily)
    )
        return false;

    m_bufferDeviceAddressSupported = vulkan12features.bufferDeviceAddress == VK_TRUE;
    m_hostQueryResetFeatureEnabled = vulkan12features.hostQueryReset == VK_TRUE;
    m_textureCompressionBcFeatureEnabled = coreDeviceFeatures.textureCompressionBC == VK_TRUE;
    m_textureCompressionAstcLdrFeatureEnabled = coreDeviceFeatures.textureCompressionASTC_LDR == VK_TRUE;
    m_textureCompressionAstcHdrFeatureEnabled = textureCompressionAstcHdrFeatureEnabled;

#if !defined(NWB_FINAL)
    logVulkanDebugDeviceConfiguration(
        scratchArena,
        physicalDeviceProperties,
        vulkan13features.maintenance4 == VK_TRUE,
        createComputeQueue,
        createCrossFamilySecondaryComputeQueue,
        secondaryComputeQueueFamily,
        createDedicatedTransferQueue,
        createCrossFamilySecondaryTransferQueue,
        secondaryTransferQueueFamily
    );
#endif
    finalizeVulkanQueueConfiguration(createComputeQueue);

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

