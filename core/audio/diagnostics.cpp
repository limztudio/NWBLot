// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "diagnostics.h"
#include "mixer.h"
#include "samples.h"

#include <global/atomic_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_diagnostics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_Arena("core/audio/diagnostics");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE void Accumulate(const SIMDVectorSingle first, const SIMDVectorSingle second, SIMDVectorSingle& peak, SIMDVectorSingle& squares, SIMDVectorSingle& overs)noexcept{
    const SIMDVectorSingle a = VectorAbs(first);
    const SIMDVectorSingle b = VectorAbs(second);
    peak = VectorMax(peak, VectorMax(a, b));
    squares = VectorMultiplyAdd(a, a, squares);
    squares = VectorMultiplyAdd(b, b, squares);
    const SIMDVectorSingle framePeaks = VectorMax(VectorPermute<0, 2, 4, 6>(a, b), VectorPermute<1, 3, 5, 7>(a, b));
    overs = VectorAdd(overs, VectorSelect(VectorZero(), s_SIMDOne, VectorGreater(framePeaks, s_SIMDOne)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioDiagnostics::reset()noexcept{
    m_commandOverflows = 0u;
    m_timelineOverflows = 0u;
    m_session.store(AllocateServiceIdentity(), MemoryOrder::release);
}

void AudioDiagnostics::release()noexcept{
    m_session.store(0u, MemoryOrder::relaxed);
    m_active = nullptr;
    m_storage.reset();
    m_arena.reset();
}

AudioMixerReport AudioDiagnostics::read()noexcept{
    Storage& storage = *m_storage;
    if(storage.middle.load(MemoryOrder::acquire) & s_Fresh)
        storage.front = storage.middle.exchange(storage.front, MemoryOrder::acq_rel) & ~s_Fresh;
    const Reading& data = storage.buffers[storage.front];
    if(data.session != m_session.load(MemoryOrder::relaxed))
        return {};
    return data.report;
}

void AudioDiagnostics::begin(const u64 frame, const u32 frames, const u32 buses, const u32 commands)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 session = m_session.load(MemoryOrder::acquire);
    if(!session){
        m_active = nullptr;
        return;
    }
    Storage& storage = *m_storage;
    Reading& current = storage.buffers[storage.back];
    const Reading& previous = storage.buffers[storage.last];
    AudioMixerReport& report = current.report;
    if(current.session != session){
        current.session = session;
        report = {};
    }
    if(previous.session != session){
        report.firstFrame = frame;
        storage.measured = 0u;
        for(u32 i = 0u; i < buses; ++i)
            storage.levels[i] = {};
    }
    else{
        const AudioMixerReport& last = previous.report;
        report.firstFrame = last.firstFrame;
        report.measuredFrames = last.measuredFrames;
        report.blocks = last.blocks;
        report.commands = last.commands;
        report.lateActions = last.lateActions;
        report.starvedFrames = last.starvedFrames;
        report.streamErrors = last.streamErrors;
        report.peakTimeline = last.peakTimeline;
        report.peakCommands = last.peakCommands;
    }
    report.busCount = buses;
    report.blockFrames = frames;
    report.measuredFrames += frames;
    ++report.blocks;
    report.commands += commands;
    report.peakCommands = Max(report.peakCommands, commands);
    m_active = &report;
}

void AudioDiagnostics::measure(const u32 bus, const Span<const f32> samples, const f32 gain, const Span<f32> clipped)noexcept NWB_AUDIO_NONBLOCKING{
    static_assert(s_AudioMaxBuses <= 32u);
    m_storage->measured |= 1u << bus;
    Level& level = m_storage->levels[bus];
    const SIMDVectorSingle scale = VectorReplicate(gain);
    SIMDVectorSingle peak = level.peak;
    SIMDVectorSingle squares = level.squares;
    SIMDVectorSingle overs = VectorZero();
    usize i = 0u;
    for(; i + 8u <= samples.size(); i += 8u){
        const SIMDVectorSingle first = VectorMultiply(LoadAudioSamples<4u>(samples.subspan(i)), scale);
        const SIMDVectorSingle second = VectorMultiply(LoadAudioSamples<4u>(samples.subspan(i + 4u)), scale);
        __hidden_audio_diagnostics::Accumulate(first, second, peak, squares, overs);
        if(!clipped.empty()){
            StoreAudioSamples<4u>(clipped.subspan(i), ClampAudioSamples(first));
            StoreAudioSamples<4u>(clipped.subspan(i + 4u), ClampAudioSamples(second));
        }
    }
    if(i < samples.size()){
        const Span<const f32> tail = samples.subspan(i);
        const SIMDVectorSingle first = VectorMultiply(tail.size() >= 4u ? LoadAudioSamples<4u>(tail) : LoadAudioSamples<2u>(tail), scale);
        const SIMDVectorSingle second = tail.size() == 6u ? VectorMultiply(LoadAudioSamples<2u>(tail.subspan(4u)), scale) : VectorZero();
        __hidden_audio_diagnostics::Accumulate(first, second, peak, squares, overs);
        if(!clipped.empty()){
            if(tail.size() >= 4u)
                StoreAudioSamples<4u>(clipped.subspan(i), ClampAudioSamples(first));
            else
                StoreAudioSamples<2u>(clipped.subspan(i), ClampAudioSamples(first));
            if(tail.size() == 6u)
                StoreAudioSamples<2u>(clipped.subspan(i + 4u), ClampAudioSamples(second));
        }
    }
    level.peak = peak;
    level.squares = squares;
    level.overFrames += static_cast<u32>(VectorGetX(overs) + VectorGetY(overs) + VectorGetZ(overs) + VectorGetW(overs));
}

void AudioDiagnostics::finish()noexcept NWB_AUDIO_NONBLOCKING{
    if(!m_active)
        return;
    Storage& storage = *m_storage;
    AudioMixerReport& report = *m_active;
    const f32 frameScale = 1.0f / static_cast<f32>(report.blockFrames);
    const f64 totalScale = 1.0 / static_cast<f64>(report.measuredFrames);
    for(u32 pending = storage.measured; pending; pending &= pending - 1u){
        const u32 i = CountTrailingZeros(pending);
        Level& level = storage.levels[i];
        AudioBusMeter& meter = report.buses[i];
        const SIMDVectorSingle peak = VectorMax(level.peak, VectorSwizzle<2, 3, 0, 1>(level.peak));
        meter.peakLeft = VectorGetX(peak);
        meter.peakRight = VectorGetY(peak);
        level.heldLeft = Max(level.heldLeft, meter.peakLeft);
        level.heldRight = Max(level.heldRight, meter.peakRight);
        meter.heldLeft = level.heldLeft;
        meter.heldRight = level.heldRight;
        meter.overFrames = level.overFrames;
        const SIMDVectorSingle squares = VectorAdd(level.squares, VectorSwizzle<2, 3, 0, 1>(level.squares));
        const f32 left = VectorGetX(squares);
        const f32 right = VectorGetY(squares);
        level.energyLeft += static_cast<f64>(left);
        level.energyRight += static_cast<f64>(right);
        const SIMDVectorSingle rms = VectorSqrt(VectorSet(left * frameScale, right * frameScale, static_cast<f32>(level.energyLeft * totalScale), static_cast<f32>(level.energyRight * totalScale)));
        meter.rmsLeft = VectorGetX(rms);
        meter.rmsRight = VectorGetY(rms);
        meter.integratedRmsLeft = VectorGetZ(rms);
        meter.integratedRmsRight = VectorGetW(rms);
        level.peak = VectorZero();
        level.squares = VectorZero();
    }

    storage.last = storage.back;
    storage.back = storage.middle.exchange(storage.back | s_Fresh, MemoryOrder::acq_rel) & ~s_Fresh;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioMixer::RequiredDiagnosticsBytes(){
    return Alloc::PersistentArena::StructureAlignedSize(sizeof(AudioDiagnostics::Storage), alignof(AudioDiagnostics::Storage));
}

Expected<void, AudioError::Enum> AudioMixer::enableDiagnostics(const usize memoryBudgetBytes){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(m_diagnostics.m_session.load(MemoryOrder::relaxed))
        return MakeUnexpected(AudioError::AlreadyRunning);
    const usize required = RequiredDiagnosticsBytes();
    if(memoryBudgetBytes < required)
        return MakeUnexpected(AudioError::DiagnosticsBudgetExceeded);
    if(!m_diagnostics.m_storage){
        auto& arena = m_diagnostics.m_arena.emplace(__hidden_audio_diagnostics::s_Arena, required);
        m_diagnostics.m_storage = MakePersistentUnique<AudioDiagnostics::Storage>(arena);
        if(!m_diagnostics.m_storage){
            m_diagnostics.m_arena.reset();
            return MakeUnexpected(AudioError::OutOfMemory);
        }
    }
    m_diagnostics.reset();
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::resetDiagnostics()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!m_diagnostics.m_session.load(MemoryOrder::relaxed))
        return MakeUnexpected(AudioError::DiagnosticsDisabled);
    m_diagnostics.reset();
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::disableDiagnostics()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    m_diagnostics.m_session.store(0u, MemoryOrder::release);
    return {};
}

Expected<AudioMixerReport, AudioError::Enum> AudioMixer::diagnostics()noexcept{
    const auto voices = stats();
    if(!voices)
        return MakeUnexpected(voices.error());
    if(!m_diagnostics.m_session.load(MemoryOrder::relaxed))
        return MakeUnexpected(AudioError::DiagnosticsDisabled);

    AudioMixerReport report = m_diagnostics.read();
    report.voices = *voices;
    report.commandOverflows = m_diagnostics.m_commandOverflows;
    report.timelineOverflows = m_diagnostics.m_timelineOverflows;
    report.queuedCommands = static_cast<u32>(m_published.load(MemoryOrder::relaxed) - m_consumed.load(MemoryOrder::acquire));
    report.busCount = m_dsp.m_config.busCount;
    return report;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

