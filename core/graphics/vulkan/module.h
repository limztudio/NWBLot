// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <core/task/cpu/scheduler.h>
#include <core/graphics/api.h>
#include <core/graphics/spirv_entry_point.h>

#include <global/expected.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_DefaultUploadSuballocationAlignment = 256;
inline constexpr u64 s_AccelerationStructureAlignment = 256;
inline constexpr u64 s_TlasInstanceDataAlignment = 16u;

namespace ObjectTypes{
    inline constexpr ObjectType s_Queue                               = 0x00030004;
    inline constexpr ObjectType s_DeviceMemory                        = 0x00030006;
    inline constexpr ObjectType s_Buffer                              = 0x00030007;
    inline constexpr ObjectType s_Image                               = 0x00030008;
    inline constexpr ObjectType s_ImageView                           = 0x00030009;
    inline constexpr ObjectType s_AccelerationStructureKHR            = 0x0003000a;
    inline constexpr ObjectType s_Pipeline                            = 0x00030013;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Device;
typedef Handle<Device> DeviceHandle;

struct VulkanNativeQueueDesc{
    VkQueue queue = VK_NULL_HANDLE;
    u32 familyIndex = Limit<u32>::s_Max;
    u32 queueIndex = Limit<u32>::s_Max;
};

struct VulkanPhysicalQueueDesc{
    u32 nativeQueueIndex = Limit<u32>::s_Max;
    u32 timestampValidBits = 0u;
    CommandQueue::Enum queueClass = CommandQueue::kCount;
    GpuQueueCapability::Mask capabilities = GpuQueueCapability::None;
    b8 dedicated = false;
    b8 primaryForClass = false;
};

struct DeviceDesc{
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
    VolkInstanceTable instanceDispatch = {};
    VolkDeviceTable deviceDispatch = {};

    const VulkanNativeQueueDesc* nativeQueues = nullptr;
    usize nativeQueueCount = 0u;
    const VulkanPhysicalQueueDesc* physicalQueues = nullptr;
    usize physicalQueueCount = 0u;

    GraphicsAllocator& allocator;
    CpuTaskScheduler& cpuScheduler;

    VkAllocationCallbacks* allocationCallbacks = nullptr;

    const AStringView* instanceExtensions = nullptr;
    usize numInstanceExtensions = 0;

    const AStringView* deviceExtensions = nullptr;
    usize numDeviceExtensions = 0;

    b8 bufferDeviceAddressSupported = false;
    b8 hostQueryResetFeatureEnabled = false;
    b8 textureCompressionBcFeatureEnabled = false;
    b8 textureCompressionAstcLdrFeatureEnabled = false;
    b8 textureCompressionAstcHdrFeatureEnabled = false;
    b8 independentBlendFeatureEnabled = false;
    b8 fullDrawIndexUint32FeatureEnabled = false;
    b8 multiDrawIndirectFeatureEnabled = false;
    b8 drawIndirectFirstInstanceFeatureEnabled = false;
    b8 meshShaderFeatureEnabled = false;
    b8 accelerationStructureFeatureEnabled = false;
    b8 rayTracingPipelineFeatureEnabled = false;
    b8 rayTracingPipelineTraceRaysIndirectFeatureEnabled = false;
    b8 rayQueryFeatureEnabled = false;
    b8 opacityMicromapFeatureEnabled = false;
    b8 clusterAccelerationStructureFeatureEnabled = false;
    b8 rayTracingInvocationReorderFeatureEnabled = false;
    b8 rayTracingInvocationReorderExtFeatureEnabled = false;
    b8 cooperativeVectorFeatureEnabled = false;
    b8 cooperativeVectorTrainingFeatureEnabled = false;
    b8 subgroupSizeControlFeatureEnabled = false;
    b8 computeFullSubgroupsFeatureEnabled = false;
    b8 bufferFloat32AtomicAddEnabled = false;
    b8 sharedFloat32AtomicAddEnabled = false;
    b8 imageFloat32AtomicAddEnabled = false;
    b8 bufferFloat32AtomicMinMaxEnabled = false;
    b8 sharedFloat32AtomicMinMaxEnabled = false;
    b8 imageFloat32AtomicMinMaxEnabled = false;
    SpirvShaderFeatures enabledShaderFeatures;
    b8 meshTaskShaderSupported = false;
    b8 rayTracingSpheresSupported = false;
    b8 rayTracingLinearSweptSpheresSupported = false;
    b8 gpuCrashDiagnosticsEnabled = false;

    GpuDescriptorHeapAbi bindlessHeapAbi;
    Path pipelineCacheDirectory;
    Filesystem::FilesystemFactory filesystemFactory;


public:
    explicit DeviceDesc(GraphicsAllocator& allocatorRef, CpuTaskScheduler& cpuSchedulerRef)noexcept
        : allocator(allocatorRef)
        , cpuScheduler(cpuSchedulerRef)
        , pipelineCacheDirectory(allocatorRef.getObjectArena())
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


extern Expected<DeviceHandle> CreateDevice(const DeviceDesc& desc);

extern TStringView ResultToString(VkResult result)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

