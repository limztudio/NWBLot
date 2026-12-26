// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "renderer.h"

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_renderer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_MixerArena("core/audio/mixer");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioRenderer::RequiredMixerBytes(const AudioMixerConfig& config){
    return AudioMixer::RequiredBytes(config);
}

Expected<void, AudioError::Enum> AudioRenderer::start(const AudioMixerConfig& config){
    return prepare(config, RequiredMixerBytes(config));
}

Expected<void, AudioError::Enum> AudioRenderer::prepare(const AudioMixerConfig& config, const usize required){
    if(m_arena)
        return MakeUnexpected(AudioError::AlreadyRunning);
    if(required == 0u)
        return MakeUnexpected(AudioError::InvalidMixerConfig);
    if(config.memoryBudgetBytes < required)
        return MakeUnexpected(AudioError::MixerBudgetExceeded);

    m_arena.emplace(__hidden_audio_renderer::s_MixerArena, required);
    ScopeExit rollback([this]()noexcept{ m_arena.reset(); });
    if(const auto result = m_mixer.prepare(*m_arena, config); !result)
        return MakeUnexpected(result.error());
    m_phase = 0u;
    m_sampleClock = 0u;
    rollback.release();
    return {};
}

void AudioRenderer::stop()noexcept{
    m_mixer.release();
    m_arena.reset();
}

Expected<void, AudioError::Enum> AudioRenderer::setTestTone(const f32 frequencyHz, const f32 amplitude)noexcept{
    if(!IsFinite(frequencyHz) || frequencyHz <= 0.0f || frequencyHz >= s_AudioSampleRate * 0.5f || !IsFinite(amplitude) || amplitude < 0.0f || amplitude > 1.0f)
        return MakeUnexpected(AudioError::InvalidTone);

    m_tone.store(Tone{ frequencyHz, amplitude }, MemoryOrder::relaxed);
    return {};
}

void AudioRenderer::reset()noexcept{
    m_mixer.reset();
    m_sampleClock = 0u;
    m_phase = 0u;
}

Expected<void, AudioError::Enum> AudioRenderer::render(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    static_assert(s_AudioChannels == 2u);
    if(interleaved.size() % s_AudioChannels != 0u)
        return MakeUnexpected(AudioError::IncompleteFrame);
    if(interleaved.empty())
        return {};

    const Tone tone = m_tone.load(MemoryOrder::relaxed);
    const usize frames = interleaved.size() / s_AudioChannels;
    const u64 step = static_cast<u64>(static_cast<f64>(tone.frequencyHz) * (0x1p64 / s_AudioSampleRate));
    if(tone.amplitude == 0.0f){
        FOUNDATION_MEMSET(interleaved.data(), 0, interleaved.size_bytes());
        m_phase += step * frames;
    }
    else{
        const SIMDVectorSingle radians = VectorReplicate(s_TwoPi * 0x1p-32f);
        const SIMDVectorSingle gain = VectorReplicate(tone.amplitude);
        for(usize frame = 0u; frame < frames; frame += 4u){
            const SIMDVectorSingle phases = VectorSet(
                static_cast<f32>(m_phase >> 32u),
                static_cast<f32>((m_phase + step) >> 32u),
                static_cast<f32>((m_phase + 2u * step) >> 32u),
                static_cast<f32>((m_phase + 3u * step) >> 32u)
            );
            const SIMDVectorSingle samples = VectorMultiply(VectorSin(VectorMultiply(phases, radians)), gain);
            const usize count = Min<usize>(4u, frames - frame);
            const Array<SIMDVectorSingle, 2u> stereo = {
                VectorSwizzle<0, 0, 1, 1>(samples),
                VectorSwizzle<2, 2, 3, 3>(samples)
            };
            const usize bytes = count * s_AudioChannels * sizeof(f32);
            FOUNDATION_MEMCPY(interleaved.data() + frame * s_AudioChannels, bytes, stereo.data(), bytes);
            m_phase += count * step;
        }
    }

    if(m_arena){
        constexpr usize s_BlockSamples = s_AudioBlockFrames * s_AudioChannels;
        for(usize i = 0u; i < interleaved.size(); i += s_BlockSamples)
            m_mixer.mix(interleaved.subspan(i, Min(s_BlockSamples, interleaved.size() - i)), m_sampleClock + i / s_AudioChannels);
    }
    m_sampleClock += frames;
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

