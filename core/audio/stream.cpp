// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "stream.h"

#include <global/scope_exit.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioStream::RequiredMixerBytes(const AudioMixerConfig& config){
    const usize mixer = AudioRenderer::RequiredMixerBytes(config);
    return mixer == 0u ? 0u : mixer + Alloc::PersistentArena::StructureAlignedSize(sizeof(OutputBuffer), alignof(OutputBuffer));
}

AudioStream::~AudioStream()noexcept{
    stop();
}

Expected<void, AudioError::Enum> AudioStream::start(const AudioMixerConfig& config){
    if(m_worker.joinable())
        return MakeUnexpected(AudioError::AlreadyRunning);

    if(const auto result = m_renderer.prepare(config, RequiredMixerBytes(config)); !result)
        return MakeUnexpected(result.error());
    ScopeExit rollback([this]()noexcept{
        m_output.reset();
        m_renderer.stop();
    });

    m_output = MakePersistentUnique<OutputBuffer>(*m_renderer.m_arena);
    if(!m_output)
        return MakeUnexpected(AudioError::OutOfMemory);

    m_read.store(0u, MemoryOrder::relaxed);
    m_written.store(0u, MemoryOrder::relaxed);
    m_refills.store(0u, MemoryOrder::relaxed);
    m_busyNs.store(0u, MemoryOrder::relaxed);
    m_lastRefillNs.store(0u, MemoryOrder::relaxed);
    m_peakRefillNs.store(0u, MemoryOrder::relaxed);
    m_missedDeadlines.store(0u, MemoryOrder::relaxed);
    m_underrunFrames.store(0u, MemoryOrder::relaxed);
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
    m_output.reset();
    m_renderer.stop();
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
        const auto& buffer = m_output->samples;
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
        m_underrunFrames.fetch_add(requested - frames, MemoryOrder::relaxed);
        m_underruns.fetch_add(1u, MemoryOrder::relaxed);
    }
    return frames;
}

AudioOutputStats AudioStream::outputStats()const noexcept{
    AudioOutputStats result;
    result.consumedFrames = m_read.load(MemoryOrder::acquire);
    result.writtenFrames = m_written.load(MemoryOrder::acquire);
    if(result.writtenFrames >= result.consumedFrames)
        result.queuedFrames = static_cast<u32>(Min<u64>(s_AudioBufferFrames, result.writtenFrames - result.consumedFrames));
    result.underrunFrames = m_underrunFrames.load(MemoryOrder::relaxed);
    result.underruns = m_underruns.load(MemoryOrder::relaxed);
    result.refills = m_refills.load(MemoryOrder::relaxed);
    result.busyNs = m_busyNs.load(MemoryOrder::relaxed);
    result.lastRefillNs = m_lastRefillNs.load(MemoryOrder::relaxed);
    result.peakRefillNs = m_peakRefillNs.load(MemoryOrder::relaxed);
    result.missedDeadlines = m_missedDeadlines.load(MemoryOrder::relaxed);
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioStream::process()noexcept{
    refill();
    m_written.notify_one();
    while(!m_stop.try_acquire_until(TimerAddMS(TimerNow(), s_RefillIntervalMS)))
        refill();
}

void AudioStream::refill()noexcept{
    const u64 queued = m_renderer.sampleClock() - m_read.load(MemoryOrder::acquire);
    const u64 blocks = (s_AudioBufferFrames - queued) / s_AudioBlockFrames;
    if(blocks == 0u)
        return;

    const Timer begin = TimerNow();
    renderAhead(blocks);
    const u64 elapsed = DurationInNS<u64>(TimerNow(), begin);
    const u64 deadline = blocks * s_AudioBlockFrames * 1000000000u / s_AudioSampleRate;
    m_refills.store(m_refills.load(MemoryOrder::relaxed) + 1u, MemoryOrder::relaxed);
    m_busyNs.store(m_busyNs.load(MemoryOrder::relaxed) + elapsed, MemoryOrder::relaxed);
    m_lastRefillNs.store(elapsed, MemoryOrder::relaxed);
    if(elapsed > m_peakRefillNs.load(MemoryOrder::relaxed))
        m_peakRefillNs.store(elapsed, MemoryOrder::relaxed);
    if(elapsed > deadline)
        m_missedDeadlines.store(m_missedDeadlines.load(MemoryOrder::relaxed) + 1u, MemoryOrder::relaxed);
    m_written.store(m_renderer.sampleClock(), MemoryOrder::release);
}

void AudioStream::renderAhead(const u64 blocks)noexcept NWB_AUDIO_NONBLOCKING{
    auto& buffer = m_output->samples;
    for(u64 i = 0u; i < blocks; ++i){
        const usize offset = (m_renderer.sampleClock() % s_AudioBufferFrames) * s_AudioChannels;
        const Span<f32> block(buffer.data() + offset, s_AudioBlockFrames * s_AudioChannels);
        if(!m_renderer.render(block))
            TerminateInvariant();
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

