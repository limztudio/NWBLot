// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/context/backend_resource_context.h>
#include <core/graphics/vulkan/context/backend_core_context.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


class VulkanNativeResourceRegistry final : NoCopy{
    friend struct VulkanBdaTree;


private:
    struct BdaIntervalNode{
        u64 baseAddress = 0u;
        u64 byteSize = 0u;
        u64 endAddress = 0u;
        u64 minBaseAddress = 0u;
        u64 maxEndAddress = 0u;
        Buffer* buffer = nullptr;
        BdaIntervalNode* left = nullptr;
        BdaIntervalNode* right = nullptr;
        i32 height = 1;
    };


public:
    explicit VulkanNativeResourceRegistry(Alloc::GlobalArena& arena);
    ~VulkanNativeResourceRegistry()noexcept;


public:
    [[nodiscard]] b8 tryRegisterBuffer(VkBuffer nativeBuffer, Buffer& buffer);
    void unregisterBuffer(VkBuffer nativeBuffer, Buffer& buffer)noexcept;
    [[nodiscard]] b8 tryRegisterTexture(VkImage nativeImage, Texture& texture);
    void unregisterTexture(VkImage nativeImage, Texture& texture)noexcept;
    [[nodiscard]] b8 isTextureRegistered(VkImage nativeImage, const Texture& texture)const noexcept;
    void registerBufferDeviceAddress(u64 deviceAddress, u64 byteSize, Buffer& buffer);
    void unregisterBufferDeviceAddress(Buffer& buffer)noexcept;
    [[nodiscard]] b8 resolveBufferDeviceAddress(u64 deviceAddress, Buffer*& outRetainedBuffer, u64& outByteOffset)const noexcept;


private:
    Alloc::GlobalArena& m_arena;
    HashMap<u64, NotNull<Buffer*>, Alloc::GlobalArena, Hasher<u64>, EqualTo<u64>> m_bufferNativeIdentities;
    HashMap<VkImage, NotNull<Texture*>, Alloc::GlobalArena, Hasher<VkImage>, EqualTo<VkImage>> m_textureNativeIdentities;
    HashMap<const Buffer*, BdaIntervalNode*, Alloc::GlobalArena, Hasher<const Buffer*>, EqualTo<const Buffer*>> m_bdaNodesByBuffer;
    BdaIntervalNode* m_bdaRoot = nullptr;
    mutable Futex m_bufferNativeIdentityMutex;
    mutable Futex m_textureNativeIdentityMutex;
    mutable Futex m_bufferDeviceAddressMutex;
};


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

