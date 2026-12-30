// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "device_detail.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/graphics/vulkan/raytracing/raytracing_internal.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_device_query{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] VulkanDetail::RayTracingCapabilityInputs CollectRayTracingCapabilityInputs(const VulkanContext& context)noexcept{
    VulkanDetail::RayTracingCapabilityInputs inputs;
    inputs.accelerationStructureExtensionEnabled = context.extensions.khrAccelerationStructure;
    inputs.accelerationStructureFeatureEnabled = context.accelerationStructureFeatureEnabled;
    inputs.createAccelerationStructureEntryPointAvailable = context.deviceDispatch.vkCreateAccelerationStructureKHR != nullptr;
    inputs.destroyAccelerationStructureEntryPointAvailable = context.deviceDispatch.vkDestroyAccelerationStructureKHR != nullptr;
    inputs.getAccelerationStructureBuildSizesEntryPointAvailable = context.deviceDispatch.vkGetAccelerationStructureBuildSizesKHR != nullptr;
    inputs.getAccelerationStructureDeviceAddressEntryPointAvailable = context.deviceDispatch.vkGetAccelerationStructureDeviceAddressKHR != nullptr;
    inputs.cmdBuildAccelerationStructuresEntryPointAvailable = context.deviceDispatch.vkCmdBuildAccelerationStructuresKHR != nullptr;

    inputs.rayTracingPipelineExtensionEnabled = context.extensions.khrRayTracingPipeline;
    inputs.rayTracingPipelineFeatureEnabled = context.rayTracingPipelineFeatureEnabled;
    inputs.rayTracingPipelineTraceRaysIndirectFeatureEnabled = context.rayTracingPipelineTraceRaysIndirectFeatureEnabled;
    inputs.createRayTracingPipelinesEntryPointAvailable = context.deviceDispatch.vkCreateRayTracingPipelinesKHR != nullptr;
    inputs.getRayTracingShaderGroupHandlesEntryPointAvailable = context.deviceDispatch.vkGetRayTracingShaderGroupHandlesKHR != nullptr;
    inputs.cmdTraceRaysEntryPointAvailable = context.deviceDispatch.vkCmdTraceRaysKHR != nullptr;
    inputs.cmdTraceRaysIndirectEntryPointAvailable = context.deviceDispatch.vkCmdTraceRaysIndirectKHR != nullptr;

    inputs.opacityMicromapExtensionEnabled = context.extensions.extOpacityMicromap;
    inputs.opacityMicromapFeatureEnabled = context.opacityMicromapFeatureEnabled;
    inputs.createMicromapEntryPointAvailable = context.deviceDispatch.vkCreateMicromapEXT != nullptr;
    inputs.destroyMicromapEntryPointAvailable = context.deviceDispatch.vkDestroyMicromapEXT != nullptr;
    inputs.getMicromapBuildSizesEntryPointAvailable = context.deviceDispatch.vkGetMicromapBuildSizesEXT != nullptr;
    inputs.cmdBuildMicromapsEntryPointAvailable = context.deviceDispatch.vkCmdBuildMicromapsEXT != nullptr;
    return inputs;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Device::queryFeatureSupport(Feature::Enum feature)const noexcept{
    const VulkanDetail::RayTracingCapabilityInputs rayTracingCapabilities = __hidden_device_query::CollectRayTracingCapabilityInputs(m_context);

    switch(feature){
    case Feature::RayTracingAccelStruct:
        return VulkanDetail::SupportsRayTracingAccelStruct(rayTracingCapabilities);
    case Feature::RayTracingPipeline:
        return VulkanDetail::SupportsRayTracingPipeline(rayTracingCapabilities);
    case Feature::RayTracingIndirectDispatch:
        return VulkanDetail::SupportsRayTracingIndirectDispatch(rayTracingCapabilities);
    case Feature::RayQuery:
        return m_context.extensions.khrRayQuery && m_context.rayQueryFeatureEnabled && VulkanDetail::SupportsRayTracingAccelStruct(rayTracingCapabilities);
    case Feature::ShaderExecutionReordering:
        return (m_context.extensions.extRayTracingInvocationReorder && m_context.rayTracingInvocationReorderExtFeatureEnabled) || (m_context.extensions.nvRayTracingInvocationReorder && m_context.rayTracingInvocationReorderFeatureEnabled);
    case Feature::Spheres:
        return m_context.extensions.nvRayTracingLinearSweptSpheres && m_context.rayTracingLinearSweptSpheresFeatures.spheres == VK_TRUE && queryFeatureSupport(Feature::RayTracingPipeline);
    case Feature::LinearSweptSpheres:
        return m_context.extensions.nvRayTracingLinearSweptSpheres && m_context.rayTracingLinearSweptSpheresFeatures.linearSweptSpheres == VK_TRUE && queryFeatureSupport(Feature::RayTracingPipeline);
    case Feature::RayTracingOpacityMicromap:
        return VulkanDetail::SupportsRayTracingOpacityMicromap(rayTracingCapabilities);
    case Feature::RayTracingClusters:
        return
            m_context.extensions.nvClusterAccelerationStructure
            && m_context.clusterAccelerationStructureFeatureEnabled
            && VulkanDetail::SupportsRayTracingPipeline(rayTracingCapabilities)
            && m_context.deviceDispatch.vkGetClusterAccelerationStructureBuildSizesNV
            && m_context.deviceDispatch.vkCmdBuildClusterAccelerationStructureIndirectNV
        ;
    case Feature::CooperativeVectorInferencing:
        return
            m_context.extensions.nvCooperativeVector
            && m_context.coopVecFeatures.cooperativeVector == VK_TRUE
            && m_context.instanceDispatch.vkGetPhysicalDeviceCooperativeVectorPropertiesNV
            && m_context.deviceDispatch.vkConvertCooperativeVectorMatrixNV
            && m_context.deviceDispatch.vkCmdConvertCooperativeVectorMatrixNV
        ;
    case Feature::CooperativeVectorTraining:
        return
            m_context.extensions.nvCooperativeVector
            && m_context.coopVecFeatures.cooperativeVector == VK_TRUE
            && m_context.coopVecFeatures.cooperativeVectorTraining == VK_TRUE
            && m_context.instanceDispatch.vkGetPhysicalDeviceCooperativeVectorPropertiesNV
            && m_context.deviceDispatch.vkConvertCooperativeVectorMatrixNV
            && m_context.deviceDispatch.vkCmdConvertCooperativeVectorMatrixNV
        ;
    case Feature::Meshlets:
        return m_context.extensions.extMeshShader && m_context.meshShaderFeatures.meshShader == VK_TRUE && m_context.deviceDispatch.vkCmdDrawMeshTasksEXT;
    case Feature::SubgroupSizeControl:
        return m_context.subgroupSizeControlFeatureEnabled && m_context.subgroupSizeControlProperties.maxSubgroupSize != 0u;
    case Feature::QuadOperations:
        return (m_context.subgroupProperties.supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT) != 0u;
    case Feature::BufferFloat32AtomicAdd:
        return m_context.bufferFloat32AtomicAddEnabled;
    case Feature::SharedFloat32AtomicAdd:
        return m_context.sharedFloat32AtomicAddEnabled;
    case Feature::ImageFloat32AtomicAdd:
        return m_context.imageFloat32AtomicAddEnabled;
    case Feature::BufferFloat32AtomicMinMax:
        return m_context.bufferFloat32AtomicMinMaxEnabled;
    case Feature::SharedFloat32AtomicMinMax:
        return m_context.sharedFloat32AtomicMinMaxEnabled;
    case Feature::ImageFloat32AtomicMinMax:
        return m_context.imageFloat32AtomicMinMaxEnabled;
    case Feature::ShaderFloat64:
        return m_context.enabledShaderFeatures.shaderFloat64;
    case Feature::ShaderInt8:
        return m_context.enabledShaderFeatures.shaderInt8;
    case Feature::StorageBuffer8BitAccess:
        return m_context.enabledShaderFeatures.storageBuffer8BitAccess;
    case Feature::UniformAndStorageBuffer8BitAccess:
        return m_context.enabledShaderFeatures.uniformAndStorageBuffer8BitAccess;
    case Feature::UniformAndStorageBuffer16BitAccess:
        return m_context.enabledShaderFeatures.uniformAndStorageBuffer16BitAccess;
    default:
        return false;
    }
}

WaveLaneCountRange Device::getWaveLaneCounts()const noexcept{
    const u32 defaultCount = m_context.subgroupProperties.subgroupSize;
    if(!m_context.subgroupSizeControlFeatureEnabled || m_context.subgroupSizeControlProperties.maxSubgroupSize == 0u)
        return { defaultCount, defaultCount, ShaderType::None };

    ShaderType::Mask requiredStages = ShaderType::None;
    const VkShaderStageFlags vkStages = m_context.subgroupSizeControlProperties.requiredSubgroupSizeStages;
    if((vkStages & VK_SHADER_STAGE_VERTEX_BIT) != 0u)
        requiredStages |= ShaderType::Vertex;
    if((vkStages & VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT) != 0u)
        requiredStages |= ShaderType::Hull;
    if((vkStages & VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) != 0u)
        requiredStages |= ShaderType::Domain;
    if((vkStages & VK_SHADER_STAGE_GEOMETRY_BIT) != 0u)
        requiredStages |= ShaderType::Geometry;
    if((vkStages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0u)
        requiredStages |= ShaderType::Pixel;
    if((vkStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0u)
        requiredStages |= ShaderType::Compute;
    if((vkStages & VK_SHADER_STAGE_TASK_BIT_EXT) != 0u)
        requiredStages |= ShaderType::Amplification;
    if((vkStages & VK_SHADER_STAGE_MESH_BIT_EXT) != 0u)
        requiredStages |= ShaderType::Mesh;
    if((vkStages & VK_SHADER_STAGE_RAYGEN_BIT_KHR) != 0u)
        requiredStages |= ShaderType::RayGeneration;
    if((vkStages & VK_SHADER_STAGE_ANY_HIT_BIT_KHR) != 0u)
        requiredStages |= ShaderType::AnyHit;
    if((vkStages & VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR) != 0u)
        requiredStages |= ShaderType::ClosestHit;
    if((vkStages & VK_SHADER_STAGE_MISS_BIT_KHR) != 0u)
        requiredStages |= ShaderType::Miss;
    if((vkStages & VK_SHADER_STAGE_INTERSECTION_BIT_KHR) != 0u)
        requiredStages |= ShaderType::Intersection;
    if((vkStages & VK_SHADER_STAGE_CALLABLE_BIT_KHR) != 0u)
        requiredStages |= ShaderType::Callable;
    return {
        m_context.subgroupSizeControlProperties.minSubgroupSize,
        m_context.subgroupSizeControlProperties.maxSubgroupSize,
        requiredStages
    };
}

u64 Device::getMaxStorageBufferRange()const noexcept{
    return static_cast<u64>(m_context.physicalDeviceProperties.limits.maxStorageBufferRange);
}

FormatSupport::Mask Device::queryFormatSupport(const Format::Enum format)noexcept{
    if(Format::IsBlockCompressedFormat(format))
        return m_compressedFormatSupport[static_cast<usize>(format)];

    return queryFormatSupportUncached(format);
}

void Device::probeCompressedTextureFormats(){
    constexpr FormatSupport::Mask s_RequiredReadableSupport = FormatSupport::Texture | FormatSupport::ShaderSample;

    u32 readableAstcLdrFormatCount = 0u;
    u32 readableAstcHdrFormatCount = 0u;
    u32 readableBcFormatCount = 0u;
    u32 astcLdrFormatCount = 0u;
    u32 astcHdrFormatCount = 0u;
    u32 bcFormatCount = 0u;
    for(u32 formatValue = static_cast<u32>(Format::BC1_UNORM); formatValue <= static_cast<u32>(Format::ASTC_12x12_FLOAT); ++formatValue){
        const Format::Enum format = static_cast<Format::Enum>(formatValue);
        FormatSupport::Mask support = queryFormatSupportUncached(format);
        if((support & FormatSupport::Texture) == FormatSupport::Texture && !canCreateSampledTextureFormat(format)){
            support &= ~(s_RequiredReadableSupport | FormatSupport::ShaderLoad);
        }
        m_compressedFormatSupport[formatValue] = support;

        const b8 readable = (support & s_RequiredReadableSupport) == s_RequiredReadableSupport;
        if(Format::IsASTCCompressedFormat(format)){
            if(Format::IsASTCHdrFormat(format)){
                ++astcHdrFormatCount;
                if(readable)
                    ++readableAstcHdrFormatCount;
            }
            else{
                ++astcLdrFormatCount;
                if(readable)
                    ++readableAstcLdrFormatCount;
            }
        }
        else{
            FOUNDATION_ASSERT(Format::IsBCCompressedFormat(format));
            ++bcFormatCount;
            if(readable)
                ++readableBcFormatCount;
        }
    }

    NWB_LOGGER_INFO(
        FOUNDATION_TEXT("Vulkan: compressed texture probe found {}/{} readable ASTC LDR formats, {}/{} readable ASTC HDR formats, and {}/{} readable BC formats.")
        , readableAstcLdrFormatCount
        , astcLdrFormatCount
        , readableAstcHdrFormatCount
        , astcHdrFormatCount
        , readableBcFormatCount
        , bcFormatCount
    );
}

FormatSupport::Mask Device::queryFormatSupportUncached(const Format::Enum format)const noexcept{
    const VulkanDetail::CompressedTextureFeatureState compressedTextureFeatures{
        .bcEnabled = m_context.textureCompressionBcFeatureEnabled,
        .astcLdrEnabled = m_context.textureCompressionAstcLdrFeatureEnabled,
        .astcHdrEnabled = m_context.textureCompressionAstcHdrFeatureEnabled,
    };
    if(!VulkanDetail::IsCompressedTextureFormatFeatureEnabled(format, compressedTextureFeatures))
        return FormatSupport::None;

    const VkFormat vkFormat = VulkanDetail::ConvertFormat(format);
    if(vkFormat == VK_FORMAT_UNDEFINED)
        return FormatSupport::None;

    VkFormatProperties props;
    m_context.instanceDispatch.vkGetPhysicalDeviceFormatProperties(m_context.physicalDevice, vkFormat, &props);

    FormatSupport::Mask support = FormatSupport::None;

    VkFormatFeatureFlags features = props.optimalTilingFeatures;

    if(features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)
        support |= FormatSupport::Texture | FormatSupport::ShaderLoad;
    if(features & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
        support |= FormatSupport::DepthStencil;
    if(features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)
        support |= FormatSupport::RenderTarget;
    if(features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)
        support |= FormatSupport::Blendable;
    if(features & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
        support |= FormatSupport::ShaderUavStore;
    if(features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)
        support |= FormatSupport::ShaderSample;

    VkFormatFeatureFlags bufferFeatures = props.bufferFeatures;
    if(bufferFeatures & VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT)
        support |= FormatSupport::Buffer;
    if(bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)
        support |= FormatSupport::Buffer;

    return support;
}

b8 Device::canCreateSampledTextureFormat(const Format::Enum format)const{
    const VkFormat vkFormat = VulkanDetail::ConvertFormat(format);
    if(vkFormat == VK_FORMAT_UNDEFINED)
        return false;

    auto imageFormatInfo = VulkanDetail::MakeVkStruct<VkPhysicalDeviceImageFormatInfo2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2);
    imageFormatInfo.format = vkFormat;
    imageFormatInfo.type = VK_IMAGE_TYPE_2D;
    imageFormatInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageFormatInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    auto imageFormatProperties = VulkanDetail::MakeVkStruct<VkImageFormatProperties2>(VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2);
    const VkResult res = m_context.instanceDispatch.vkGetPhysicalDeviceImageFormatProperties2(m_context.physicalDevice, &imageFormatInfo, &imageFormatProperties);
    if(res == VK_SUCCESS)
        return true;

    if(res != VK_ERROR_FORMAT_NOT_SUPPORTED){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: Failed to probe sampled texture format {}: {}"), ConvertString(GetFormatInfo(format).getName()), ResultToString(res));
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

