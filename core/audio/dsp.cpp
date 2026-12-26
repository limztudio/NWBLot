// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "dsp.h"

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_dsp{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_MaxSends = 128u;
inline constexpr u32 s_MaxEffects = 64u;
inline constexpr u32 s_MaxDelayFrames = 60u * s_AudioSampleRate;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr u32 HistoryWords(const u32 samples)noexcept{
    return (samples + 63u) / 64u;
}

template<typename T>
[[nodiscard]] usize ArrayBytes(const usize count){
    return count == 0u ? 0u : Alloc::PersistentArena::StructureAlignedSize(sizeof(T) * count, alignof(T));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioDsp::RequiredBytes(const AudioMixerConfig& config){
    if(config.busCount == 0u || config.busCount > s_AudioMaxBuses || config.sendCapacity > __hidden_audio_dsp::s_MaxSends || config.effectCapacity > __hidden_audio_dsp::s_MaxEffects || config.delayFrameCapacity > __hidden_audio_dsp::s_MaxDelayFrames)
        return 0u;

    const usize buses = __hidden_audio_dsp::ArrayBytes<Bus>(config.busCount);
    const usize sends = __hidden_audio_dsp::ArrayBytes<AudioBusSend>(config.sendCapacity);
    const usize effects = __hidden_audio_dsp::ArrayBytes<Effect>(config.effectCapacity);
    const usize buffers = __hidden_audio_dsp::ArrayBytes<Buffer>(config.busCount - 1u);
    const usize history = __hidden_audio_dsp::ArrayBytes<f32>(config.delayFrameCapacity * s_AudioChannels);
    const usize written = __hidden_audio_dsp::ArrayBytes<u64>(__hidden_audio_dsp::HistoryWords(config.delayFrameCapacity * s_AudioChannels));
    const usize levels = __hidden_audio_dsp::ArrayBytes<SnapshotLevel>(config.busCount);
    return 2u * (buses + sends + effects + written) + buffers + history + levels;
}

b8 AudioDsp::ValidGain(const f32 gain)noexcept{
    return IsFinite(gain) && gain >= 0.0f && gain <= 4.0f;
}

Expected<void, AudioError::Enum> AudioDsp::prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config){
    ScopeExit rollback([this]()noexcept{ release(); });

    for(Plan& plan : m_plans){
        plan.buses = MakePersistentUnique<Bus[]>(arena, config.busCount);
        if(config.sendCapacity != 0u)
            plan.sends = MakePersistentUnique<AudioBusSend[]>(arena, config.sendCapacity);
        if(config.effectCapacity != 0u)
            plan.effects = MakePersistentUnique<Effect[]>(arena, config.effectCapacity);
        if(config.delayFrameCapacity != 0u){
            plan.written = MakePersistentUnique<u64[]>(arena, __hidden_audio_dsp::HistoryWords(config.delayFrameCapacity * s_AudioChannels));
            if(!plan.written)
                return MakeUnexpected(AudioError::OutOfMemory);
        }
        if(!plan.buses || (config.sendCapacity != 0u && !plan.sends) || (config.effectCapacity != 0u && !plan.effects))
            return MakeUnexpected(AudioError::OutOfMemory);
    }

    m_levels = MakePersistentUnique<SnapshotLevel[]>(arena, config.busCount);
    if(!m_levels)
        return MakeUnexpected(AudioError::OutOfMemory);

    if(config.busCount > 1u){
        m_buffers = MakePersistentUnique<Buffer[]>(arena, config.busCount - 1u);
        if(!m_buffers)
            return MakeUnexpected(AudioError::OutOfMemory);
    }
    if(config.delayFrameCapacity != 0u){
        m_history = MakePersistentUnique<f32[]>(arena, config.delayFrameCapacity * s_AudioChannels);
        if(!m_history)
            return MakeUnexpected(AudioError::OutOfMemory);
    }

    if(const auto result = m_plans[0].compile({}, config); !result)
        return MakeUnexpected(result.error());

    m_config = config;
    rollback.release();
    return {};
}

void AudioDsp::reset()noexcept{
    if(!m_levels)
        return;
    for(u32 i = 0u; i < m_config.busCount; ++i)
        m_levels[i] = {};
    m_fadeFrames = 0u;
    m_fadeRemaining = 0u;
    m_snapshotPending.store(false, MemoryOrder::relaxed);
    m_snapshotCancelled.store(false, MemoryOrder::relaxed);
    m_pending.store(false, MemoryOrder::relaxed);
    m_touched = 0u;
    m_plans[1u - m_active].clearEffects();
    m_plans[m_active].reset();
}

void AudioDsp::release()noexcept{
    m_levels.reset();
    m_fadeFrames = 0u;
    m_fadeRemaining = 0u;
    m_snapshotPending.store(false, MemoryOrder::relaxed);
    m_snapshotCancelled.store(false, MemoryOrder::relaxed);
    m_history.reset();
    m_buffers.reset();
    m_plans = {};
    m_active = 0u;
    m_touched = 0u;
    m_pending.store(false, MemoryOrder::relaxed);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioDsp::stage(const AudioDspGraph& graph)noexcept{
    if(m_pending.load(MemoryOrder::acquire))
        return MakeUnexpected(AudioError::GraphPending);
    if(const auto result = m_plans[1u - m_active].compile(graph, m_config); !result)
        return MakeUnexpected(result.error());

    m_pending.store(true, MemoryOrder::release);
    return {};
}

void AudioDsp::activate()noexcept NWB_AUDIO_NONBLOCKING{
    m_active = 1u - m_active;
    m_pending.store(false, MemoryOrder::release);
}

Expected<void, AudioError::Enum> AudioDsp::stageSnapshot(const Span<const AudioBusLevel> levels)noexcept{
    if(m_snapshotCancelled.load(MemoryOrder::acquire) || m_snapshotPending.load(MemoryOrder::acquire))
        return MakeUnexpected(AudioError::SnapshotPending);
    if(levels.size() > m_config.busCount)
        return MakeUnexpected(AudioError::InvalidSnapshot);

    u32 mask = 0u;
    for(const AudioBusLevel& level : levels){
        if(!validBus(level.bus))
            return MakeUnexpected(AudioError::InvalidBus);
        const u32 bit = 1u << level.bus;
        if((mask & bit) || !ValidGain(level.gain))
            return MakeUnexpected(AudioError::InvalidSnapshot);
        mask |= bit;
    }
    for(u32 i = 0u; i < m_config.busCount; ++i)
        m_levels[i].pending = 1.0f;
    for(const AudioBusLevel& level : levels)
        m_levels[level.bus].pending = level.gain;

    m_snapshotPending.store(true, MemoryOrder::release);
    return {};
}

void AudioDsp::activateSnapshot(const u32 frames)noexcept NWB_AUDIO_NONBLOCKING{
    const f32 weight = m_fadeRemaining ? static_cast<f32>(m_fadeRemaining) / static_cast<f32>(m_fadeFrames) : 0.0f;
    for(u32 i = 0u; i < m_config.busCount; ++i){
        SnapshotLevel& level = m_levels[i];
        level.start = level.start * weight + level.target * (1.0f - weight);
        level.target = level.pending;
    }
    m_fadeRemaining = m_fadeFrames = frames;
    m_snapshotPending.store(false, MemoryOrder::release);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioDsp::Plan::clearEffects()noexcept{
    while(effectCount != 0u)
        effects[--effectCount].release();
    historyWords = 0u;
}

void AudioDsp::Plan::reset()noexcept{
    if(historyWords != 0u)
        FOUNDATION_MEMSET(written.get(), 0, historyWords * sizeof(u64));
    for(u32 i = 0u; i < effectCount; ++i)
        effects[i].processor->reset();
}

b8 AudioDsp::Plan::sort(const u32 busCount)noexcept{
    Array<u32, s_AudioMaxBuses> incoming{};
    for(u32 i = 1u; i < busCount; ++i){
        const Bus& bus = buses[i];
        ++incoming[bus.parent];
        for(u32 j = 0u; j < bus.sendCount; ++j)
            ++incoming[sends[bus.firstSend + j].destination];
    }

    u32 ready = 0u;
    for(u32 i = 0u; i < busCount; ++i){
        if(incoming[i] == 0u)
            order[ready++] = i;
    }
    for(u32 i = 0u; i < ready; ++i){
        if(order[i] == s_AudioMasterBus)
            continue;

        const Bus& bus = buses[order[i]];
        if(--incoming[bus.parent] == 0u)
            order[ready++] = bus.parent;
        for(u32 j = 0u; j < bus.sendCount; ++j){
            const u32 destination = sends[bus.firstSend + j].destination;
            if(--incoming[destination] == 0u)
                order[ready++] = destination;
        }
    }
    return ready == busCount;
}

Expected<void, AudioError::Enum> AudioDsp::Plan::compile(const AudioDspGraph& graph, const AudioMixerConfig& config)noexcept{
    if(graph.sends.size() > config.sendCapacity || graph.effects.size() > config.effectCapacity)
        return MakeUnexpected(AudioError::DspCapacityExceeded);
    if(graph.buses.size() > config.busCount)
        return MakeUnexpected(AudioError::InvalidDspGraph);

    for(u32 i = 0u; i < config.busCount; ++i)
        buses[i] = {};

    u32 configured = 0u;
    for(const AudioBusDesc& desc : graph.buses){
        if(desc.bus >= config.busCount || desc.parent >= config.busCount)
            return MakeUnexpected(AudioError::InvalidBus);
        if((configured & (1u << desc.bus)) != 0u || !ValidGain(desc.gain) || (desc.bus == s_AudioMasterBus && desc.parent != s_AudioMasterBus))
            return MakeUnexpected(AudioError::InvalidDspGraph);

        configured |= 1u << desc.bus;
        buses[desc.bus] = { .parent = desc.parent, .gain = desc.gain, .muted = desc.muted };
    }
    for(const AudioBusSend& send : graph.sends){
        if(send.source >= config.busCount || send.destination >= config.busCount)
            return MakeUnexpected(AudioError::InvalidBus);
        if(send.source == s_AudioMasterBus || !ValidGain(send.gain))
            return MakeUnexpected(AudioError::InvalidDspGraph);
    }
    for(const AudioEffectDesc& effect : graph.effects){
        if(effect.bus >= config.busCount)
            return MakeUnexpected(AudioError::InvalidBus);
    }

    u32 sendCount = 0u;
    for(u32 i = 0u; i < config.busCount; ++i){
        Bus& bus = buses[i];
        bus.firstSend = sendCount;
        u32 destinations = 1u << bus.parent;
        for(const AudioBusSend& send : graph.sends){
            if(send.source != i)
                continue;
            if((destinations & (1u << send.destination)) != 0u)
                return MakeUnexpected(AudioError::InvalidDspGraph);
            destinations |= 1u << send.destination;
            sends[sendCount++] = send;
        }
        bus.sendCount = sendCount - bus.firstSend;
    }
    if(!sort(config.busCount))
        return MakeUnexpected(AudioError::InvalidDspGraph);

    clearEffects();
    ScopeExit rollback([this]()noexcept{ clearEffects(); });

    u32 usedSamples = 0u;
    for(u32 i = 0u; i < config.busCount; ++i){
        Bus& bus = buses[i];
        bus.firstEffect = effectCount;
        for(u32 stage = 0u; stage < 2u; ++stage){
            for(const AudioEffectDesc& desc : graph.effects){
                if(desc.bus != i || desc.bypass || desc.postFader != (stage != 0u))
                    continue;

                Effect& effect = effects[effectCount++];
                if(const auto result = effect.compile(desc, config.delayFrameCapacity * s_AudioChannels, usedSamples); !result)
                    return MakeUnexpected(result.error());
            }
            if(stage == 0u)
                bus.preFaderCount = effectCount - bus.firstEffect;
        }
        bus.effectCount = effectCount - bus.firstEffect;
    }

    historyWords = __hidden_audio_dsp::HistoryWords(usedSamples);
    reset();
    rollback.release();
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioDsp::Effect::~Effect()noexcept{
    release();
}

Expected<void, AudioError::Enum> AudioDsp::Effect::compile(const AudioEffectDesc& desc, const u32 capacity, u32& usedSamples)noexcept{
    if(!desc.m_create)
        return MakeUnexpected(AudioError::InvalidDspGraph);

    processor = AddressOf(desc.m_create(storage));
    const auto required = processor->prepare();
    if(!required)
        return MakeUnexpected(required.error());
    if(*required > capacity - usedSamples)
        return MakeUnexpected(AudioError::DspCapacityExceeded);

    offset = usedSamples;
    samples = *required;
    usedSamples += samples;
    return {};
}

void AudioDsp::Effect::release()noexcept{
    if(processor){
        DestroyAt(processor);
        processor = nullptr;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

