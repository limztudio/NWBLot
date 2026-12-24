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
    return 2u * (buses + sends + effects) + buffers + history;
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
        if(!plan.buses || (config.sendCapacity != 0u && !plan.sends) || (config.effectCapacity != 0u && !plan.effects))
            return MakeUnexpected(AudioError::OutOfMemory);
    }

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
    m_pending.store(false, MemoryOrder::relaxed);
    m_touched = 0u;
    Plan& plan = m_plans[m_active];
    plan.limiterGain = 1.0;
    for(u32 i = 0u; i < plan.effectCount; ++i)
        plan.effects[i].reset();
}

void AudioDsp::release()noexcept{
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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
    u32 usedSamples = 0u;
    effectCount = 0u;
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

        bus.firstEffect = effectCount;
        for(const AudioEffectDesc& desc : graph.effects){
            if(desc.bus != i || desc.bypass)
                continue;
            if(const auto result = effects[effectCount].compile(desc, config.delayFrameCapacity * s_AudioChannels, usedSamples); !result)
                return MakeUnexpected(result.error());
            ++effectCount;
        }
        bus.effectCount = effectCount - bus.firstEffect;
    }

    const AudioLimiterParams& limiter = graph.limiter;
    if(!IsFinite(limiter.ceiling) || limiter.ceiling <= 0.0f || limiter.ceiling > 1.0f || !IsFinite(limiter.releaseMs) || limiter.releaseMs < 0.0f || limiter.releaseMs > 10000.0f)
        return MakeUnexpected(AudioError::InvalidDspGraph);
    if(!sort(config.busCount))
        return MakeUnexpected(AudioError::InvalidDspGraph);

    limiting = limiter.enabled;
    ceiling = limiter.ceiling;
    release = limiter.releaseMs == 0.0f ? 1.0 : 1.0 - Exp(-1000.0 / (s_AudioSampleRate * static_cast<f64>(limiter.releaseMs)));
    limiterGain = 1.0;
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioDsp::Effect::compile(const AudioEffectDesc& desc, const u32 capacity, u32& usedSamples)noexcept{
    *this = {};
    type = desc.type;
    if(!IsFinite(desc.wet) || desc.wet < 0.0f || desc.wet > 1.0f)
        return MakeUnexpected(AudioError::InvalidDspGraph);
    wet = desc.wet;

    switch(type){
    case AudioEffectType::LowPass:
    case AudioEffectType::HighPass:{
        if(!IsFinite(desc.cutoffHz) || desc.cutoffHz < 1.0f || desc.cutoffHz >= s_AudioSampleRate * 0.5f)
            return MakeUnexpected(AudioError::InvalidDspGraph);
        const f64 tangent = Tan(s_DoublePi * desc.cutoffHz / s_AudioSampleRate);
        coefficient = static_cast<f32>(tangent / (1.0 + tangent));
        return {};
    }
    case AudioEffectType::Delay:
        if(desc.delayFrames == 0u)
            return MakeUnexpected(AudioError::InvalidDspGraph);
        if(desc.delayFrames > (capacity - usedSamples) / s_AudioChannels)
            return MakeUnexpected(AudioError::DspCapacityExceeded);
        delayFrames = desc.delayFrames;
        offset = usedSamples;
        usedSamples += delayFrames * s_AudioChannels;
        break;
    case AudioEffectType::Reverb:
        if(!IsFinite(desc.damping) || desc.damping < 0.0f || desc.damping > 1.0f)
            return MakeUnexpected(AudioError::InvalidDspGraph);
        if(s_ReverbSamples > capacity - usedSamples)
            return MakeUnexpected(AudioError::DspCapacityExceeded);
        coefficient = desc.damping;
        offset = usedSamples;
        usedSamples += s_ReverbSamples;
        break;
    default:
        return MakeUnexpected(AudioError::InvalidDspGraph);
    }

    if(!IsFinite(desc.feedback) || desc.feedback < 0.0f || desc.feedback > 0.99f)
        return MakeUnexpected(AudioError::InvalidDspGraph);
    feedback = desc.feedback;
    return {};
}

void AudioDsp::Effect::reset()noexcept{
    cursors = {};
    filled = 0u;
    state = VectorZero();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

