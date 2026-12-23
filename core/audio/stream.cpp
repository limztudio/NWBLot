// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "stream.h"

#include <global/scope_exit.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_stream{
    inline constexpr Name s_MixerArena("core/audio/mixer");
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioStream::MixerStorage::MixerStorage(const usize arenaBytes)
    : arena(__hidden_audio_stream::s_MixerArena, arenaBytes)
    , output(MakePersistentUnique<OutputBuffer>(arena))
{}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioStream::RequiredMixerBytes(){
    return Alloc::PersistentArena::StructureAlignedSize(sizeof(OutputBuffer), alignof(OutputBuffer));
}

AudioStream::~AudioStream()noexcept{
    stop();
}

Expected<void, AudioError::Enum> AudioStream::start(const AudioMixerConfig& config){
    if(m_worker.joinable())
        return MakeUnexpected(AudioError::AlreadyRunning);

    const usize required = RequiredMixerBytes();
    if(config.memoryBudgetBytes < required)
        return MakeUnexpected(AudioError::MixerBudgetExceeded);

    m_mixer.emplace(required);
    ScopeExit rollback([this]()noexcept{ m_mixer.reset(); });
    if(!m_mixer->output)
        return MakeUnexpected(AudioError::OutOfMemory);

    m_renderer.reset();
    m_read.store(0u, MemoryOrder::relaxed);
    m_written.store(0u, MemoryOrder::relaxed);
    m_underruns.store(0u, MemoryOrder::relaxed);
    m_worker = Thread([this]()noexcept{ process(); });
    m_written.wait(0u, MemoryOrder::acquire);
    m_readState.store(s_Running, MemoryOrder::release);
    rollback.release();
    return {};
}

void AudioStream::stop()noexcept{
    if(!m_worker.joinable())
        return;

    m_readState.fetch_and(~s_Running, MemoryOrder::acq_rel);
    m_stop.release();
    m_worker.join();
    while((m_readState.load(MemoryOrder::acquire) & s_Reading) != 0u)
        YieldThread();
    m_mixer.reset();
}

void AudioStream::process()noexcept{
    renderAhead();
    m_written.notify_one();
    while(!m_stop.try_acquire_until(TimerAddMS(TimerNow(), s_RefillIntervalMS)))
        renderAhead();
}

void AudioStream::renderAhead()noexcept NWB_AUDIO_NONBLOCKING{
    const u64 queued = m_renderer.sampleClock() - m_read.load(MemoryOrder::acquire);
    const u64 blocks = (s_AudioBufferFrames - queued) / s_AudioBlockFrames;
    if(blocks == 0u)
        return;

    auto& buffer = m_mixer->output->samples;
    for(u64 i = 0u; i < blocks; ++i){
        const usize offset = (m_renderer.sampleClock() % s_AudioBufferFrames) * s_AudioChannels;
        const Span<f32> block(buffer.data() + offset, s_AudioBlockFrames * s_AudioChannels);
        if(!m_renderer.render(block))
            TerminateInvariant();
    }
    m_written.store(m_renderer.sampleClock(), MemoryOrder::release);
}

Expected<usize, AudioError::Enum> AudioStream::read(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    u32 expected = s_Running;
    if(!m_readState.compare_exchange_strong(expected, s_Running | s_Reading, MemoryOrder::acquire, MemoryOrder::relaxed))
        return MakeUnexpected((expected & s_Running) == 0u ? AudioError::NotRunning : AudioError::ConcurrentRead);
    ScopeExit finishRead([this]()noexcept{ m_readState.fetch_and(~s_Reading, MemoryOrder::release); });
    if(interleaved.size() % s_AudioChannels != 0u)
        return MakeUnexpected(AudioError::IncompleteFrame);

    const usize requested = interleaved.size() / s_AudioChannels;
    const u64 consumed = m_read.load(MemoryOrder::relaxed);
    const usize available = static_cast<usize>(m_written.load(MemoryOrder::acquire) - consumed);
    const usize frames = Min(requested, available);
    if(frames != 0u){
        constexpr usize s_FrameBytes = sizeof(f32) * s_AudioChannels;
        const auto& buffer = m_mixer->output->samples;
        const usize offset = consumed % s_AudioBufferFrames;
        const usize first = Min(frames, s_AudioBufferFrames - offset);
        FOUNDATION_MEMCPY(interleaved.data(), interleaved.size_bytes(), buffer.data() + offset * s_AudioChannels, first * s_FrameBytes);
        if(first < frames)
            FOUNDATION_MEMCPY(interleaved.data() + first * s_AudioChannels, (requested - first) * s_FrameBytes, buffer.data(), (frames - first) * s_FrameBytes);

        m_read.store(consumed + frames, MemoryOrder::release);
    }
    if(frames < requested){
        const Span<f32> tail = interleaved.subspan(frames * s_AudioChannels);
        FOUNDATION_MEMSET(tail.data(), 0, tail.size_bytes());
        m_underruns.fetch_add(requested - frames, MemoryOrder::relaxed);
    }
    return frames;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

