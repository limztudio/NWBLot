// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "task_graph_declaration_view.h"

#include <core/graphics/rhi/command.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuPersistentStateTracker final : NoCopy{
private:
    struct PermanentState{
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
        b8 valid = false;
    };

    struct SubresourceState{
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
        MipLevel mipLevel = 0;
        ArraySlice arraySlice = 0;
    };

    struct BufferRangeState{
        BufferRange range;
        GpuPhysicalQueueId ownerQueue;
        GpuPhysicalQueueId releaseDestinationQueue;
        ResourceStates::Mask state = ResourceStates::Unknown;
        ResourceQueueSharing::Mask queueSharing = ResourceQueueSharing::Exclusive;
    };

    struct TextureEntry{
        PermanentState permanentState;
        GraphicsVector<SubresourceState> subresources;

        explicit TextureEntry(GraphicsArena& arena)noexcept
            : subresources(arena)
        {}
    };

    struct BufferEntry{
        PermanentState permanentState;
        GraphicsVector<BufferRangeState> ranges;

        explicit BufferEntry(GraphicsArena& arena)noexcept
            : ranges(arena)
        {}
    };


public:
    static void ResourceDestructionCallback(void* context, u64 resourceInstanceId)noexcept;


public:
    GpuPersistentStateTracker(GraphicsArena& arena, u16 deviceGeneration)noexcept;
    ~GpuPersistentStateTracker()noexcept = default;


public:
    void onResourceDestroyed(u64 resourceInstanceId)noexcept;
    void clear()noexcept;
    void commitAcceptedHandoff(const CommandListResourceStateHandoff& handoff);

    [[nodiscard]] b8 accumulateInitialOwnershipFamily(
        const GpuTaskGraph::DeclarationReadView& declarations,
        const GpuTaskGraphResourceView& resource,
        const GpuTaskResourceRange& resolvedRange,
        const GpuPhysicalQueueTopology& topology,
        u32& inOutFamily
    )const;

    [[nodiscard]] b8 buildPacketPersistentStateSeed(
        const Device& device,
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuSubmissionPacketId& packetID,
        CommandListResourceStateHandoff& outSeed
    )const;


private:
    void upsertTextureSubresource(TextureEntry& entry, const CommandListResourceStateHandoff::TextureState& incoming);
    void upsertBufferRange(BufferEntry& entry, const BufferRangeState& incoming);


private:
    GraphicsArena& m_arena;
    mutable Futex m_mutex;
    HashMap<u64, TextureEntry, GraphicsArena> m_textures;
    HashMap<u64, BufferEntry, GraphicsArena> m_buffers;
    u16 m_deviceGeneration = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

