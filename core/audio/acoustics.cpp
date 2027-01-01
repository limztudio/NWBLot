// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"
#include "samples.h"

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_acoustics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_Arena("core/audio/acoustics");
inline constexpr u32 s_Dry = 0u;
inline constexpr u32 s_Filtered = 1u;
inline constexpr u32 s_Room = 2u;
inline constexpr u32 s_Buffers = 3u;
inline constexpr f32 s_RampStep = 1.0f / static_cast<f32>(s_AudioSpatialRampFrames);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Levels(const AudioAcousticMix& mix)noexcept{
    return VectorSet(mix.occlusion, mix.occlusion, mix.reverb, mix.reverb);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Blend(const AudioAcousticMix& start, const AudioAcousticMix& target, const u32 remaining)noexcept{
    const SIMDVectorSingle end = Levels(target);
    const SIMDVectorSingle weight = VectorReplicate(static_cast<f32>(remaining) * s_RampStep);
    return VectorMultiplyAdd(VectorSubtract(Levels(start), end), weight, end);
}

template<usize Samples>
FOUNDATION_INLINE void Accumulate(const Span<f32> output, const SIMDVectorSingle samples)noexcept{
    const SIMDVectorSingle value = VectorAdd(LoadAudioSamples<Samples>(output), samples);
    StoreAudioSamples<Samples>(output, value);
}

template<usize Samples>
FOUNDATION_INLINE void Route(const Span<const f32> dry, const Span<const f32> filtered, const Span<f32> output, const Span<f32> room, const usize offset, const SIMDVectorSingle levels)noexcept{
    SIMDVectorSingle voice = LoadAudioSamples<Samples>(dry.subspan(offset));
    if(!filtered.empty()){
        const SIMDVectorSingle difference = VectorSubtract(LoadAudioSamples<Samples>(filtered.subspan(offset)), voice);
        voice = VectorMultiplyAdd(difference, VectorSwizzle<0, 0, 1, 1>(levels), voice);
    }
    Accumulate<Samples>(output.subspan(offset), voice);
    if(!room.empty())
        Accumulate<Samples>(room.subspan(offset), VectorMultiply(voice, VectorSwizzle<2, 2, 3, 3>(levels)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::AcousticVoice::set(const AudioAcousticMix& mix, const b8 immediate)noexcept NWB_AUDIO_NONBLOCKING{
    if(immediate){
        current = mix;
        remaining = 0u;
        filtering = false;
    }
    else{
        if(remaining){
            const SIMDVectorSingle levels = __hidden_audio_acoustics::Blend(current, target, remaining);
            current = { VectorGetX(levels), VectorGetZ(levels) };
        }
        remaining = s_AudioSpatialRampFrames;
    }
    target = mix;
}

void AudioMixer::Acoustics::reset()noexcept{
    if(!arena)
        return;
    plan.reset();
    tail = false;
    for(u32 i = 0u; i < capacity; ++i)
        voices[i] = {};
    auto& room = buffers[__hidden_audio_acoustics::s_Room].samples;
    FOUNDATION_MEMSET(room.data(), 0, room.size() * sizeof(f32));
}

void AudioMixer::Acoustics::release()noexcept{
    plan.clearEffects();
    plan.effects.reset();
    plan.written.reset();
    plan.historyWords = 0u;
    history.reset();
    buffers.reset();
    voices.reset();
    arena.reset();
    capacity = 0u;
    bus = 0u;
    samples = 0u;
    tail = false;
}

Span<f32> AudioMixer::Acoustics::scratch(const usize size)noexcept NWB_AUDIO_NONBLOCKING{
    const Span<f32> dry(buffers[__hidden_audio_acoustics::s_Dry].samples.data(), size);
    FOUNDATION_MEMSET(dry.data(), 0, dry.size_bytes());
    return dry;
}

void AudioMixer::Acoustics::route(const u32 index, const Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING{
    AcousticVoice& lane = voices[index];
    const Span<const f32> dry(buffers[__hidden_audio_acoustics::s_Dry].samples.data(), output.size());
    Span<f32> filtered;
    Span<f32> room;
    if(lane.current.occlusion != 0.0f || lane.target.occlusion != 0.0f){
        filtered = { buffers[__hidden_audio_acoustics::s_Filtered].samples.data(), output.size() };
        usize offset = dry.size() / 16u * 16u;
        if(offset)
            FOUNDATION_MEMCPY(filtered.data(), filtered.size_bytes(), dry.data(), offset * sizeof(f32));
        for(; offset + 4u <= dry.size(); offset += 4u)
            StoreAudioSamples<4u>(filtered.subspan(offset), LoadAudioSamples<4u>(dry.subspan(offset)));
        if(offset < dry.size())
            StoreAudioSamples<2u>(filtered.subspan(offset), LoadAudioSamples<2u>(dry.subspan(offset)));
        if(!lane.filtering)
            plan.effects[index].processor->reset();
        plan.process(index, 1u, filtered, { history.get(), samples });
        lane.filtering = true;
    }
    if(lane.current.reverb != 0.0f || lane.target.reverb != 0.0f){
        room = { buffers[__hidden_audio_acoustics::s_Room].samples.data(), output.size() };
        tail = true;
    }

    const SIMDVectorSingle target = __hidden_audio_acoustics::Levels(lane.target);
    usize i = 0u;
    u32 remaining = lane.remaining;
    if(remaining && output.size() >= 4u){
        const SIMDVectorSingle start = __hidden_audio_acoustics::Levels(lane.current);
        const SIMDVectorSingle change = VectorSubtract(start, target);
        const SIMDVectorSingle inverse = VectorReplicate(__hidden_audio_acoustics::s_RampStep);
        SIMDVectorSingle weight = VectorSubtract(VectorReplicate(static_cast<f32>(remaining)), VectorSet(1.0f, 2.0f, 1.0f, 2.0f));
        const usize end = 4u * Min<usize>(output.size() / 4u, (remaining + 1u) / 2u);
        for(; i < end; i += 4u){
            const SIMDVectorSingle mix = VectorMultiply(VectorMax(weight, VectorZero()), inverse);
            const SIMDVectorSingle levels = VectorMultiplyAdd(change, mix, target);
            __hidden_audio_acoustics::Route<4u>(dry, filtered, output, room, i, levels);
            weight = VectorSubtract(weight, VectorReplicate(2.0f));
        }
        remaining -= Min(remaining, static_cast<u32>(end / s_AudioChannels));
    }
    for(; i + 4u <= output.size(); i += 4u)
        __hidden_audio_acoustics::Route<4u>(dry, filtered, output, room, i, target);
    if(i < output.size()){
        SIMDVectorSingle levels = target;
        if(remaining){
            --remaining;
            levels = __hidden_audio_acoustics::Blend(lane.current, lane.target, remaining);
        }
        __hidden_audio_acoustics::Route<2u>(dry, filtered, output, room, i, levels);
    }
    lane.remaining = remaining;
    if(!lane.remaining){
        lane.current = lane.target;
        if(lane.current.occlusion == 0.0f)
            lane.filtering = false;
    }
}

void AudioMixer::Acoustics::process(const Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING{
    const Span<f32> room(buffers[__hidden_audio_acoustics::s_Room].samples.data(), output.size());
    plan.process(capacity, 1u, room, { history.get(), samples });
    tail = !plan.effects[capacity].processor->canSkipSilence();
    usize i = 0u;
    for(; i + 4u <= output.size(); i += 4u)
        __hidden_audio_acoustics::Accumulate<4u>(output.subspan(i, 4u), LoadAudioSamples<4u>(room.subspan(i)));
    if(i < output.size())
        __hidden_audio_acoustics::Accumulate<2u>(output.subspan(i, 2u), LoadAudioSamples<2u>(room.subspan(i)));
    FOUNDATION_MEMSET(room.data(), 0, room.size_bytes());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioMixer::requiredAcousticsBytes(const AudioAcousticsConfig& config)const{
    if(!m_capacity || config.historySamples > 60u * s_AudioSampleRate * s_AudioChannels)
        return 0u;
    const usize lanes = AudioDsp::ArrayBytes<AcousticVoice>(m_capacity);
    const usize effects = AudioDsp::ArrayBytes<AudioDsp::Effect>(m_capacity + 1u);
    const usize buffers = AudioDsp::ArrayBytes<AudioDsp::Buffer>(__hidden_audio_acoustics::s_Buffers);
    const usize bits = AudioDsp::ArrayBytes<u64>(AudioDsp::HistoryWords(config.historySamples));
    return lanes + effects + buffers + bits + AudioDsp::ArrayBytes<f32>(config.historySamples);
}

Expected<void, AudioError::Enum> AudioMixer::prepareAcoustics(const AudioEffectDesc& occlusion, const AudioEffectDesc& reverb, const AudioAcousticsConfig& config){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(acousticsPrepared())
        return MakeUnexpected(AudioError::AlreadyRunning);
    if(occlusion.bus != s_AudioMasterBus || !m_dsp.validBus(reverb.bus))
        return MakeUnexpected(AudioError::InvalidBus);
    if(occlusion.bypass || reverb.bypass || occlusion.postFader || reverb.postFader)
        return MakeUnexpected(AudioError::InvalidAcoustics);
    const usize required = requiredAcousticsBytes(config);
    if(!required)
        return MakeUnexpected(AudioError::InvalidAcoustics);
    if(required > config.memoryBudgetBytes)
        return MakeUnexpected(AudioError::AcousticsBudgetExceeded);

    Acoustics& state = m_acoustics;
    auto& arena = state.arena.emplace(__hidden_audio_acoustics::s_Arena, required);
    ScopeExit rollback([&state]()noexcept{ state.release(); });
    state.voices = MakePersistentUnique<AcousticVoice[]>(arena, m_capacity);
    state.buffers = MakePersistentUnique<AudioDsp::Buffer[]>(arena, __hidden_audio_acoustics::s_Buffers);
    AudioDsp::Plan& plan = state.plan;
    plan.effects = MakePersistentUnique<AudioDsp::Effect[]>(arena, m_capacity + 1u);
    if(!state.voices || !state.buffers || !plan.effects)
        return MakeUnexpected(AudioError::OutOfMemory);
    if(config.historySamples){
        state.history = MakePersistentUnique<f32[]>(arena, config.historySamples);
        plan.written = MakePersistentUnique<u64[]>(arena, AudioDsp::HistoryWords(config.historySamples));
        if(!state.history || !plan.written)
            return MakeUnexpected(AudioError::OutOfMemory);
    }

    for(u32 i = 0u; i < m_capacity; ++i){
        if(const auto result = plan.effects[i].compile(occlusion, 0u, state.samples); !result)
            return MakeUnexpected(result.error());
        ++plan.effectCount;
    }
    if(const auto result = plan.effects[m_capacity].compile(reverb, config.historySamples, state.samples); !result)
        return MakeUnexpected(result.error());
    ++plan.effectCount;
    plan.historyWords = AudioDsp::HistoryWords(state.samples);
    state.capacity = m_capacity;
    state.bus = reverb.bus;
    state.reset();
    rollback.release();
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::setAcoustics(const AudioVoiceHandle handle, const AudioAcousticMix& mix)noexcept{
    if(const auto valid = checkVoice(handle); !valid)
        return MakeUnexpected(valid.error());
    if(!validAcoustics(mix))
        return MakeUnexpected(AudioError::InvalidAcoustics);
    if(!acousticsPrepared())
        return {};
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);
    publish({
        .generation = handle.generation,
        .index = static_cast<u16>(handle.index),
        .operation = AudioMixerOperation::Acoustics,
        .volume = mix.occlusion,
        .pan = mix.reverb,
    });
    return {};
}

b8 AudioMixer::validAcoustics(const AudioAcousticMix& mix)const noexcept{
    if(!mix.enabled())
        return true;
    return acousticsPrepared() && IsFinite(mix.occlusion) && IsFinite(mix.reverb) && mix.occlusion >= 0.0f && mix.occlusion <= 1.0f && mix.reverb >= 0.0f && mix.reverb <= 1.0f;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

