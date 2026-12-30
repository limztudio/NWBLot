// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "command_buffer_resource_references.h"

#include <core/graphics/vulkan/backend.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_command_buffer_resource_references{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr usize s_LinearCapacity = 8u;
inline constexpr usize s_InitialMembershipTableCapacity = 128u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename References, typename Resource>
[[nodiscard]] b8 ContainsResource(const References& references, Resource* const key)noexcept{
    for(const auto& retained : references){
        if(retained.get() == key)
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


CommandBufferResourceReferences::CommandBufferResourceReferences(const VulkanContext& context)noexcept
    : m_resources(context.objectArena)
    , m_buffers(context.objectArena)
    , m_textures(context.objectArena)
    , m_bufferStateCommits(context.objectArena)
    , m_membershipTable(context.objectArena)
    , m_context(context)
{}

void CommandBufferResourceReferences::appendBufferStateCommit(Buffer& buffer){
    GraphicsResource* const key = &buffer;
    if((findCacheFlags(key) & (s_FlagOwned | s_FlagBuffer | s_FlagBufferStateCommit)) == (s_FlagOwned | s_FlagBuffer | s_FlagBufferStateCommit))
        return;

    if(!m_usingMembershipTable){
        retainResource(buffer);
        trackRetainedBuffer(buffer);
        if(!m_usingMembershipTable){
            for(const RetainedBufferStateCommit& commit : m_bufferStateCommits){
                if(commit.buffer.get() == &buffer){
                    updateCacheFlags(key, s_FlagOwned | s_FlagBuffer | s_FlagBufferStateCommit);
                    m_lastRetainedResource = key;
                    m_lastRetainedBuffer = &buffer;
                    return;
                }
            }
            m_bufferStateCommits.push_back(RetainedBufferStateCommit{ .buffer = MakeNotNull(&buffer) });
            updateCacheFlags(key, s_FlagOwned | s_FlagBuffer | s_FlagBufferStateCommit);
            m_lastRetainedResource = key;
            m_lastRetainedBuffer = &buffer;
            return;
        }
    }

    MembershipEntry& membership = findOrInsertMembership(key);
    retainMember(membership);
    if((membership.flags & s_FlagBuffer) == 0u){
        pushRetained(buffer);
        membership.flags |= s_FlagBuffer;
    }
    if((membership.flags & s_FlagBufferStateCommit) == 0u){
        m_bufferStateCommits.push_back(RetainedBufferStateCommit{ .buffer = MakeNotNull(&buffer) });
        membership.flags |= s_FlagBufferStateCommit;
    }
    updateCacheFlags(key, membership.flags);
    m_lastRetainedResource = key;
    m_lastRetainedBuffer = &buffer;
}

void CommandBufferResourceReferences::discardBufferStateCommits()noexcept{
    if(m_bufferStateCommits.empty())
        return;

    for(const RetainedBufferStateCommit& commit : m_bufferStateCommits){
        GraphicsResource* const key = commit.buffer.get();
        CacheSet& set = m_cache[CacheSetIndex(key)];
        if(set.generation == m_cacheGeneration){
            for(usize way = 0u; way < s_CacheWayCount; ++way){
                if(set.resources[way] == key){
                    set.flags[way] = static_cast<u8>(set.flags[way] & ~s_FlagBufferStateCommit);
                    break;
                }
            }
        }
        if(m_usingMembershipTable){
            MembershipEntry* const found = findMembershipEntry(key);
            if(!found || (found->flags & s_FlagBufferStateCommit) == 0u)
                TerminateInvariant();
            found->flags = static_cast<u8>(found->flags & ~s_FlagBufferStateCommit);
        }
    }
    m_bufferStateCommits.clear();
}

void CommandBufferResourceReferences::clear()noexcept{
    m_lastRetainedResource = nullptr;
    m_lastRetainedBuffer = nullptr;
    m_lastRetainedTexture = nullptr;
    m_lastRetainedFramebuffer = nullptr;
    m_hasDynamicReadinessResources = false;
    m_hasCloseValidationTextures = false;
    m_hasCloseValidationBuffers = false;
    m_usingMembershipTable = false;
    m_membershipCount = 0u;
    m_bufferStateCommits.clear();
    m_buffers.clear();
    m_textures.clear();
    m_resources.clear();
    if(++m_cacheGeneration == 0u){
        m_cacheGeneration = 1u;
        m_cache.fill(CacheSet{});
        for(MembershipEntry& entry : m_membershipTable)
            entry.generation = 0u;
    }
}

void CommandBufferResourceReferences::retainMember(MembershipEntry& membership){
    if((membership.flags & s_FlagOwned) == 0u){
        m_resources.emplace_back(membership.resource, Handle<GraphicsResource>::deleter_type(&m_context.objectArena));
        membership.flags |= s_FlagOwned;
    }
}

template<b8 Own, typename Resource>
void CommandBufferResourceReferences::trackTypedResourceSlow(
    Resource& resource,
    Vector<NotNull<Resource*>, Alloc::GlobalArena>& tracked,
    Resource*& lastRetained
){
    using namespace __hidden_command_buffer_resource_references;
    constexpr u8 typeFlag = IsSame_V<Resource, Buffer> ? s_FlagBuffer : s_FlagTexture;
    GraphicsResource* const key = &resource;
    if(!m_usingMembershipTable){
        const b8 ownershipReady = !Own || ContainsResource(m_resources, key);
        const b8 alreadyTracked = ContainsResource(tracked, &resource);
        if((ownershipReady || m_resources.size() < s_LinearCapacity) && (alreadyTracked || tracked.size() < s_LinearCapacity)){
            if(!ownershipReady)
                m_resources.emplace_back(key, Handle<GraphicsResource>::deleter_type(&m_context.objectArena));
            if(!alreadyTracked)
                pushRetained(resource);
            updateCacheFlags(key, Own ? static_cast<u8>(s_FlagOwned | typeFlag) : typeFlag);
        }
        else
            promoteMembershipIndex();
    }
    if(m_usingMembershipTable){
        MembershipEntry& membership = findOrInsertMembership(key);
        if constexpr(Own)
            retainMember(membership);
        if((membership.flags & typeFlag) == 0u){
            pushRetained(resource);
            membership.flags |= typeFlag;
        }
        updateCacheFlags(key, membership.flags);
    }
    if constexpr(Own){
        m_lastRetainedResource = key;
        lastRetained = &resource;
    }
}

void CommandBufferResourceReferences::retainResourceSlow(GraphicsResource& resource){
    using namespace __hidden_command_buffer_resource_references;
    GraphicsResource* const key = &resource;
    if(!m_usingMembershipTable){
        if(ContainsResource(m_resources, key)){
            updateCacheFlags(key, s_FlagOwned);
            m_lastRetainedResource = key;
            return;
        }
        if(m_resources.size() < s_LinearCapacity){
            m_resources.emplace_back(key, Handle<GraphicsResource>::deleter_type(&m_context.objectArena));
            updateCacheFlags(key, s_FlagOwned);
            m_lastRetainedResource = key;
            return;
        }
        promoteMembershipIndex();
    }

    MembershipEntry& membership = findOrInsertMembership(key);
    retainMember(membership);
    updateCacheFlags(key, membership.flags);
    m_lastRetainedResource = key;
}

void CommandBufferResourceReferences::retainBufferSlow(Buffer& buffer){
    trackTypedResourceSlow<true>(buffer, m_buffers, m_lastRetainedBuffer);
}

void CommandBufferResourceReferences::trackRetainedBufferSlow(Buffer& buffer){
    trackTypedResourceSlow<false>(buffer, m_buffers, m_lastRetainedBuffer);
}

void CommandBufferResourceReferences::retainTextureSlow(Texture& texture){
    trackTypedResourceSlow<true>(texture, m_textures, m_lastRetainedTexture);
}

void CommandBufferResourceReferences::trackRetainedTextureSlow(Texture& texture){
    trackTypedResourceSlow<false>(texture, m_textures, m_lastRetainedTexture);
}

void CommandBufferResourceReferences::retainFramebufferSlow(Framebuffer& framebuffer){
    GraphicsResource* const key = &framebuffer;
    if(!m_usingMembershipTable){
        retainResource(framebuffer);
        if(!m_usingMembershipTable){
            const b8 alreadyTracked = (findCacheFlags(key) & s_FlagFramebuffer) != 0u;
            if(!alreadyTracked){
                for(const TextureHandle& texture : framebuffer.m_resources){
                    FOUNDATION_ASSERT(texture);
                    trackRetainedTexture(*texture);
                }
            }
            if(m_usingMembershipTable){
                MembershipEntry& promoted = findOrInsertMembership(key);
                promoted.flags |= static_cast<u8>(s_FlagOwned | s_FlagFramebuffer);
                updateCacheFlags(key, promoted.flags);
            }
            else
                updateCacheFlags(key, static_cast<u8>(s_FlagOwned | s_FlagFramebuffer));
            m_lastRetainedResource = key;
            m_lastRetainedFramebuffer = &framebuffer;
            return;
        }
    }

    MembershipEntry& membership = findOrInsertMembership(key);
    retainMember(membership);
    u8 resolvedFlags = membership.flags;
    const b8 needsAttachmentScan = (resolvedFlags & s_FlagFramebuffer) == 0u;
    if(needsAttachmentScan){
        resolvedFlags |= s_FlagFramebuffer;
        membership.flags = resolvedFlags;
        const usize tableCapacity = m_membershipTable.size();
        for(const TextureHandle& texture : framebuffer.m_resources){
            FOUNDATION_ASSERT(texture);
            trackRetainedTexture(*texture);
        }
        if(m_membershipTable.size() != tableCapacity)
            resolvedFlags = findOrInsertMembership(key).flags;
    }
    updateCacheFlags(key, resolvedFlags);
    m_lastRetainedResource = key;
    m_lastRetainedFramebuffer = &framebuffer;
}

void CommandBufferResourceReferences::promoteMembershipIndex(){
    using namespace __hidden_command_buffer_resource_references;
    FOUNDATION_ASSERT(!m_usingMembershipTable);
    FOUNDATION_ASSERT(m_resources.size() <= s_LinearCapacity);
    FOUNDATION_ASSERT(m_buffers.size() <= s_LinearCapacity);
    FOUNDATION_ASSERT(m_textures.size() <= s_LinearCapacity);
    if(m_membershipTable.size() < s_InitialMembershipTableCapacity)
        m_membershipTable.resize(s_InitialMembershipTableCapacity);
    m_usingMembershipTable = true;
    m_membershipCount = 0u;
    for(const Handle<GraphicsResource>& resource : m_resources)
        findOrInsertMembership(resource.get()).flags |= s_FlagOwned;
    for(const auto buffer : m_buffers)
        findOrInsertMembership(buffer.get()).flags |= s_FlagBuffer;
    for(const auto texture : m_textures)
        findOrInsertMembership(texture.get()).flags |= s_FlagTexture;
    for(const RetainedBufferStateCommit& commit : m_bufferStateCommits)
        findOrInsertMembership(commit.buffer.get()).flags |= s_FlagBufferStateCommit;
    for(const CacheSet& set : m_cache){
        if(set.generation != m_cacheGeneration)
            continue;
        for(usize way = 0u; way < s_CacheWayCount; ++way){
            if((set.flags[way] & s_FlagFramebuffer) != 0u && set.resources[way])
                findOrInsertMembership(set.resources[way]).flags |= s_FlagFramebuffer;
        }
    }
}

void CommandBufferResourceReferences::rehashMembershipTable(const usize newCapacity){
    Vector<MembershipEntry, Alloc::GlobalArena> nextTable(m_context.objectArena);
    nextTable.resize(newCapacity);
    const usize mask = newCapacity - 1u;
    for(const MembershipEntry& entry : m_membershipTable){
        if(entry.generation != m_cacheGeneration)
            continue;
        usize index = static_cast<usize>(HashResourcePointer(entry.resource)) & mask;
        while(nextTable[index].generation == m_cacheGeneration)
            index = (index + 1u) & mask;
        nextTable[index] = entry;
    }
    m_membershipTable.swap(nextTable);
}

template<typename Resource>
b8 CommandBufferResourceReferences::requiresCloseValidation(Resource& resource, const VkSharingMode sharingMode){
    if(!resource.m_managed || resource.m_creationDesc.isVirtual){
        m_hasDynamicReadinessResources = true;
        return true;
    }
    return sharingMode == VK_SHARING_MODE_CONCURRENT
        || &resource.m_context != &m_context
        || !resource.m_gpuReady.load(MemoryOrder::acquire)
        || !resource.getQueueAdmissionSnapshot().valid();
}

void CommandBufferResourceReferences::pushRetained(Buffer& buffer){
    if(requiresCloseValidation(buffer, buffer.m_bufferInfo.sharingMode))
        m_hasCloseValidationBuffers = true;
    m_buffers.push_back(MakeNotNull(&buffer));
}

void CommandBufferResourceReferences::pushRetained(Texture& texture){
    if(requiresCloseValidation(texture, texture.m_imageInfo.sharingMode))
        m_hasCloseValidationTextures = true;
    m_textures.push_back(MakeNotNull(&texture));
}

CommandBufferResourceReferences::MembershipEntry& CommandBufferResourceReferences::findOrInsertMembership(GraphicsResource* const key){
    using namespace __hidden_command_buffer_resource_references;
    if(m_membershipTable.empty())
        m_membershipTable.resize(s_InitialMembershipTableCapacity);
    else if((m_membershipCount + 1u) * 2u > m_membershipTable.size()){
        const usize nextCapacity = m_membershipTable.size() * 2u;
        rehashMembershipTable(nextCapacity);
    }

    const usize mask = m_membershipTable.size() - 1u;
    usize index = static_cast<usize>(HashResourcePointer(key)) & mask;
    for(;;){
        MembershipEntry& entry = m_membershipTable[index];
        if(entry.generation != m_cacheGeneration){
            entry.resource = key;
            entry.generation = m_cacheGeneration;
            entry.flags = 0u;
            ++m_membershipCount;
            return entry;
        }
        if(entry.resource == key)
            return entry;
        index = (index + 1u) & mask;
    }
}

CommandBufferResourceReferences::MembershipEntry* CommandBufferResourceReferences::findMembershipEntry(GraphicsResource* const key)noexcept{
    if(m_membershipTable.empty())
        return nullptr;

    const usize mask = m_membershipTable.size() - 1u;
    usize index = static_cast<usize>(HashResourcePointer(key)) & mask;
    for(;;){
        MembershipEntry& entry = m_membershipTable[index];
        if(entry.generation != m_cacheGeneration)
            return nullptr;
        if(entry.resource == key)
            return &entry;
        index = (index + 1u) & mask;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

