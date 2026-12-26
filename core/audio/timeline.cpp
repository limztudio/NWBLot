// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"

#include <global/atomic_identity.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_timeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_Arena("core/audio/timeline");
inline constexpr u32 s_MaxActions = 4096u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::Timeline::reset()noexcept{
    for(u32 i = 0u; i < capacity; ++i)
        actions[i].order.store(0u, MemoryOrder::relaxed);
    next = 0u;
    count = 0u;
    stale = false;
}

void AudioMixer::Timeline::release()noexcept{
    heap.reset();
    actions.reset();
    arena.reset();
    capacity = 0u;
    next = 0u;
    count = 0u;
    stale = false;
}

b8 AudioMixer::Timeline::earlier(const u16 a, const u16 b)const noexcept{
    const TimedAction& first = actions[a];
    const TimedAction& second = actions[b];
    if(first.frame != second.frame)
        return first.frame < second.frame;
    return first.order.load(MemoryOrder::relaxed) < second.order.load(MemoryOrder::relaxed);
}

void AudioMixer::Timeline::push(const u16 index)noexcept NWB_AUDIO_NONBLOCKING{
    u32 at = count;
    ++count;
    while(at){
        const u32 parent = (at - 1u) / 2u;
        if(!earlier(index, heap[parent]))
            break;
        heap[at] = heap[parent];
        at = parent;
    }
    heap[at] = index;
}

void AudioMixer::Timeline::siftDown(u32 position)noexcept{
    const u16 index = heap[position];
    while(2u * position + 1u < count){
        u32 child = 2u * position + 1u;
        if(child + 1u < count && earlier(heap[child + 1u], heap[child]))
            ++child;
        if(!earlier(heap[child], index))
            break;
        heap[position] = heap[child];
        position = child;
    }
    heap[position] = index;
}

u16 AudioMixer::Timeline::pop()noexcept NWB_AUDIO_NONBLOCKING{
    const u16 result = heap[0u];
    --count;
    if(count){
        heap[0u] = heap[count];
        siftDown(0u);
    }
    return result;
}

void AudioMixer::Timeline::prune(const Span<const AudioVoice> voices)noexcept NWB_AUDIO_NONBLOCKING{
    if(!stale)
        return;
    stale = false;
    u32 live = 0u;
    for(u32 i = 0u; i < count; ++i){
        const u16 index = heap[i];
        TimedAction& action = actions[index];
        const Command& command = action.command;
        if(command.index != s_NoSlot && voices[command.index].generation != command.generation)
            action.order.store(0u, MemoryOrder::release);
        else{
            heap[live] = index;
            ++live;
        }
    }
    if(live == count)
        return;
    count = live;
    for(u32 i = count / 2u; i; --i)
        siftDown(i - 1u);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioMixer::RequiredTimelineBytes(const AudioTimelineConfig& config){
    if(!config.capacity || config.capacity > __hidden_audio_timeline::s_MaxActions)
        return 0u;
    const usize actions = Alloc::PersistentArena::StructureAlignedSize(sizeof(TimedAction) * config.capacity, alignof(TimedAction));
    const usize heap = Alloc::PersistentArena::StructureAlignedSize(sizeof(u16) * config.capacity, alignof(u16));
    return actions + heap;
}

Expected<void, AudioError::Enum> AudioMixer::prepareTimeline(const AudioTimelineConfig& config){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(m_timeline.arena)
        return MakeUnexpected(AudioError::AlreadyRunning);
    const usize required = RequiredTimelineBytes(config);
    if(!required)
        return MakeUnexpected(AudioError::InvalidTimelineConfig);
    if(required > config.memoryBudgetBytes)
        return MakeUnexpected(AudioError::TimelineBudgetExceeded);

    m_timeline.arena.emplace(__hidden_audio_timeline::s_Arena, required);
    ScopeExit rollback([this]()noexcept{ m_timeline.arena.reset(); });
    auto actions = MakePersistentUnique<TimedAction[]>(*m_timeline.arena, config.capacity);
    auto heap = MakePersistentUnique<u16[]>(*m_timeline.arena, config.capacity);
    if(!actions || !heap)
        return MakeUnexpected(AudioError::OutOfMemory);
    m_timeline.actions = Move(actions);
    m_timeline.heap = Move(heap);
    m_timeline.capacity = config.capacity;
    rollback.release();
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::clearTimeline()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);
    publish({ .operation = AudioMixerOperation::ClearTimeline });
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<u16, AudioError::Enum> AudioMixer::reserveAction()noexcept{
    if(!m_timeline.capacity){
        if(const auto prepared = prepareTimeline(); !prepared)
            return MakeUnexpected(prepared.error());
    }
    for(u32 i = 0u; i < m_timeline.capacity; ++i){
        const u32 index = (m_timeline.next + i) % m_timeline.capacity;
        if(!m_timeline.actions[index].order.load(MemoryOrder::acquire))
            return static_cast<u16>(index);
    }
    return MakeUnexpected(AudioError::TimelineFull);
}

Expected<void, AudioError::Enum> AudioMixer::submit(const Command& command, const u64 time)noexcept{
    if(!time){
        publish(command);
        return {};
    }
    const auto index = reserveAction();
    if(!index)
        return MakeUnexpected(index.error());
    schedule(*index, command, time, 0u);
    return {};
}

void AudioMixer::schedule(const u16 index, const Command& command, const u64 frame, const u64 stopTime)noexcept{
    TimedAction& action = m_timeline.actions[index];
    action.frame = frame;
    action.stopTime = stopTime;
    action.command = command;
    action.order.store(AllocateServiceIdentity(), MemoryOrder::relaxed);
    m_timeline.next = (index + 1u) % m_timeline.capacity;
    publish({ .argument = index, .operation = AudioMixerOperation::Schedule });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

