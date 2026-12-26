// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"

#include <global/atomic_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_diagnostics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_Arena("core/audio/diagnostics");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Samples>
FOUNDATION_INLINE void Accumulate(const Span<const f32> source, const SIMDVectorSingle gain, SIMDVectorSingle& peak, SIMDVectorSingle& squares, SIMDVectorSingle& overs)noexcept{
    SIMDVectorSingle input = VectorZero();
    FOUNDATION_MEMCPY(&input, sizeof(input), source.data(), Samples * sizeof(f32));
    const SIMDVectorSingle values = VectorAbs(VectorMultiply(input, gain));
    peak = VectorMax(peak, values);
    squares = VectorMultiplyAdd(values, values, squares);
    const SIMDVectorSingle over = VectorGreater(VectorMax(values, VectorSwizzle<1, 0, 3, 2>(values)), s_SIMDOne);
    overs = VectorAdd(overs, VectorSelect(VectorZero(), s_SIMDOne, over));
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
    Reading& current = storage.current;
    AudioMixerReport& report = current.report;
    if(current.session != session){
        current.session = session;
        report = {};
        report.firstFrame = frame;
        report.busCount = buses;
        for(u32 i = 0u; i < buses; ++i)
            storage.levels[i] = {};
    }
    else{
        for(u32 i = 0u; i < buses; ++i){
            storage.levels[i].peak = VectorZero();
            storage.levels[i].squares = VectorZero();
        }
    }
    report.blockFrames = frames;
    report.measuredFrames += frames;
    ++report.blocks;
    report.commands += commands;
    report.peakCommands = Max(report.peakCommands, commands);
    m_active = &report;
}

void AudioDiagnostics::measure(const u32 bus, const Span<const f32> samples, const f32 gain)noexcept NWB_AUDIO_NONBLOCKING{
    if(gain == 0.0f)
        return;
    Level& level = m_storage->levels[bus];
    const SIMDVectorSingle scale = VectorReplicate(gain);
    SIMDVectorSingle overs = VectorZero();
    usize i = 0u;
    for(; i + 4u <= samples.size(); i += 4u)
        __hidden_audio_diagnostics::Accumulate<4u>(samples.subspan(i), scale, level.peak, level.squares, overs);
    if(i < samples.size())
        __hidden_audio_diagnostics::Accumulate<2u>(samples.subspan(i), scale, level.peak, level.squares, overs);
    m_active->buses[bus].overFrames += static_cast<u32>(VectorGetX(overs) + VectorGetZ(overs));
}

void AudioDiagnostics::finish()noexcept NWB_AUDIO_NONBLOCKING{
    if(!m_active)
        return;
    Storage& storage = *m_storage;
    AudioMixerReport& report = *m_active;
    const f32 frameScale = 1.0f / static_cast<f32>(report.blockFrames);
    const f64 totalScale = 1.0 / static_cast<f64>(report.measuredFrames);
    for(u32 i = 0u; i < report.busCount; ++i){
        Level& level = storage.levels[i];
        AudioBusMeter& meter = report.buses[i];
        const SIMDVectorSingle peak = VectorMax(level.peak, VectorSwizzle<2, 3, 0, 1>(level.peak));
        meter.peakLeft = VectorGetX(peak);
        meter.peakRight = VectorGetY(peak);
        meter.heldLeft = Max(meter.heldLeft, meter.peakLeft);
        meter.heldRight = Max(meter.heldRight, meter.peakRight);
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
    }

    // The worker owns back and the control thread owns front. Only the middle index changes hands.
    storage.buffers[storage.back] = storage.current;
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

