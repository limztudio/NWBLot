// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "stream.h"

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioStream::~AudioStream()noexcept{
    stop();
}

Expected<void, AudioError::Enum> AudioStream::start(){
    if(m_worker.joinable())
        return MakeUnexpected(AudioError::AlreadyRunning);

    m_renderer.reset();
    m_read.store(0u, MemoryOrder::relaxed);
    m_written.store(0u, MemoryOrder::relaxed);
    m_underruns.store(0u, MemoryOrder::relaxed);
    m_worker = Thread([this]()noexcept{ process(); });
    m_written.wait(0u, MemoryOrder::acquire);
    m_running.store(true, MemoryOrder::release);
    return {};
}

void AudioStream::stop()noexcept{
    if(!m_worker.joinable())
        return;

    m_running.store(false, MemoryOrder::release);
    m_stop.release();
    m_worker.join();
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

    for(u64 i = 0u; i < blocks; ++i){
        const usize offset = (m_renderer.sampleClock() % s_AudioBufferFrames) * s_AudioChannels;
        const Span<f32> block(m_buffer.data() + offset, s_AudioBlockFrames * s_AudioChannels);
        if(!m_renderer.render(block))
            TerminateInvariant();
    }
    m_written.store(m_renderer.sampleClock(), MemoryOrder::release);
}

Expected<usize, AudioError::Enum> AudioStream::read(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    if(!m_running.load(MemoryOrder::acquire))
        return MakeUnexpected(AudioError::NotRunning);
    if(interleaved.size() % s_AudioChannels != 0u)
        return MakeUnexpected(AudioError::IncompleteFrame);

    const usize requested = interleaved.size() / s_AudioChannels;
    const u64 consumed = m_read.load(MemoryOrder::relaxed);
    const usize available = static_cast<usize>(m_written.load(MemoryOrder::acquire) - consumed);
    const usize frames = Min(requested, available);
    if(frames != 0u){
        constexpr usize s_FrameBytes = sizeof(f32) * s_AudioChannels;
        const usize offset = consumed % s_AudioBufferFrames;
        const usize first = Min(frames, s_AudioBufferFrames - offset);
        FOUNDATION_MEMCPY(interleaved.data(), interleaved.size_bytes(), m_buffer.data() + offset * s_AudioChannels, first * s_FrameBytes);
        if(first < frames)
            FOUNDATION_MEMCPY(interleaved.data() + first * s_AudioChannels, (requested - first) * s_FrameBytes, m_buffer.data(), (frames - first) * s_FrameBytes);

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

