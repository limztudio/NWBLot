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

void AudioRenderer::stop()noexcept{
    m_mixer.release();
    m_arena.reset();
}

Expected<void, AudioError::Enum> AudioRenderer::render(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    if(!m_arena)
        return MakeUnexpected(AudioError::NotRunning);
    if(interleaved.size() % s_AudioChannels != 0u)
        return MakeUnexpected(AudioError::IncompleteFrame);

    constexpr usize s_BlockSamples = s_AudioBlockFrames * s_AudioChannels;
    for(usize i = 0u; i < interleaved.size(); i += s_BlockSamples)
        renderBlock(interleaved.subspan(i, Min(s_BlockSamples, interleaved.size() - i)), false);
    return {};
}

void AudioRenderer::reset()noexcept{
    m_mixer.reset();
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
    rollback.release();
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

