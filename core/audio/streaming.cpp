// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "streaming.h"

#include <core/task/cpu/scheduler.h>

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_streaming{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_Arena("core/audio/streaming");
inline constexpr u32 s_MaxStreams = 64u;
inline constexpr u32 s_MaxBufferFrames = 1u << 20u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioStreamLane::Request::Request(const GatePtr& gate, const u64 ticket)noexcept
    : m_gate(gate)
    , m_ticket(ticket)
{}

AudioStreamLane::Request::~Request()noexcept{
    if(!m_gate)
        return;

    u64 expected = m_ticket;
    if(m_gate->ticket.compare_exchange_strong(expected, 0u, MemoryOrder::release, MemoryOrder::relaxed) && m_ticket == s_Running)
        m_gate->ticket.notify_all();
}

void AudioStreamLane::Request::operator()(){
    u64 expected = m_ticket;
    if(!m_gate->ticket.compare_exchange_strong(expected, s_Running, MemoryOrder::acquire, MemoryOrder::relaxed))
        return;

    m_ticket = s_Running;
    m_gate->lane->refill();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioStreamLane::assign(const Reservation& reservation)noexcept{
    m_decoder.reset();
    m_gate->lane = this;
    m_source = reservation.source;
    m_path = reservation.path;
    m_owner = reservation.index;
    m_info = {};
    m_looping.store(reservation.looping, MemoryOrder::relaxed);
    m_opened.store(false, MemoryOrder::relaxed);
    m_seekGeneration.store(1u, MemoryOrder::relaxed);
    m_bufferGeneration.store(0u, MemoryOrder::relaxed);
    m_error.store(AudioError::None, MemoryOrder::relaxed);
    m_published.store(reservation.startFrame, MemoryOrder::relaxed);
    m_consumed.store(reservation.startFrame, MemoryOrder::relaxed);
    m_starved.store(0u, MemoryOrder::relaxed);
    m_waiting = {};
}

void AudioStreamLane::cancelRead(const b8 wait)noexcept{
    u64 ticket = m_gate->ticket.load(MemoryOrder::acquire);
    while(ticket != 0u){
        if(ticket == s_Running){
            if(!wait)
                return;
            m_gate->ticket.wait(s_Running, MemoryOrder::acquire);
            ticket = m_gate->ticket.load(MemoryOrder::acquire);
        }
        else if(m_gate->ticket.compare_exchange_strong(ticket, 0u, MemoryOrder::acq_rel, MemoryOrder::acquire))
            break;
    }
    m_decoder.reset();
    m_gate->lane = nullptr;
    m_source = nullptr;
}

b8 AudioStreamLane::idle()const noexcept{
    return m_gate->ticket.load(MemoryOrder::acquire) == 0u;
}

AudioStreamSnapshot AudioStreamLane::snapshot()const noexcept{
    const u64 buffered = m_bufferGeneration.load(MemoryOrder::acquire);
    const u64 end = m_published.load(MemoryOrder::acquire);
    const u64 begin = m_consumed.load(MemoryOrder::acquire);
    const auto error = m_error.load(MemoryOrder::acquire);
    const b8 current = buffered == m_seekGeneration.load(MemoryOrder::acquire);
    const b8 ready = current && error == AudioError::None;
    return {
        .starvedFrames = m_starved.load(MemoryOrder::relaxed),
        .bufferedFrames = ready && end > begin && end - begin <= m_capacity ? static_cast<u32>(end - begin) : 0u,
        .sampleRate = ready ? m_info.sampleRate : 0u,
        .frameCount = ready ? m_info.frameCount : 0u,
        .ready = ready,
        .error = current ? error : AudioError::None,
    };
}

Expected<b8, AudioError::Enum> AudioStreamLane::service(CpuTaskScheduler& scheduler){
    if(!m_source || !idle())
        return false;

    if(m_seekGeneration.load(MemoryOrder::acquire) == m_bufferGeneration.load(MemoryOrder::acquire)){
        if(m_error.load(MemoryOrder::acquire) != AudioError::None)
            return false;
        const u64 begin = m_consumed.load(MemoryOrder::acquire);
        const u64 end = m_published.load(MemoryOrder::relaxed);
        if(end > begin + m_capacity / 2u)
            return false;
        if(!m_looping.load(MemoryOrder::relaxed) && end >= begin + m_info.frameCount - begin % m_info.frameCount)
            return false;
    }

    if(!scheduler.isParallelEnabled()){
        refill();
        return true;
    }

    if(++m_ticket <= s_Running)
        m_ticket = s_Running + 1u;
    m_gate->ticket.store(m_ticket, MemoryOrder::release);
    const CpuTaskOptions options{ .cost = CpuTaskCost::Any, .priority = CpuTaskPriority::Background };
    if(!scheduler.submitDetached(Request(m_gate, m_ticket), options, nullptr, 0u))
        return MakeUnexpected(AudioError::StreamTaskRejected);
    return true;
}

void AudioStreamLane::refill(){
    const u64 request = m_seekGeneration.load(MemoryOrder::acquire);
    const auto result = fill(request);
    if(!result){
        m_decoder.reset();
        m_error.store(result.error() == AudioError::None ? AudioError::StreamReadFailed : result.error(), MemoryOrder::release);
    }
    else if(request != m_bufferGeneration.load(MemoryOrder::relaxed))
        m_error.store(AudioError::None, MemoryOrder::release);
    m_bufferGeneration.store(request, MemoryOrder::release);
}

Expected<void, AudioError::Enum> AudioStreamLane::fill(const u64 request){
    if(m_decoder.format().frameCount == 0u){
        if(const auto opened = m_source->open(m_path, m_decoder); !opened)
            return MakeUnexpected(opened.error());
        const AudioStreamInfo format = m_decoder.format();
        if(format.frameCount == 0u)
            return MakeUnexpected(AudioError::InvalidStream);
        if(!m_opened.load(MemoryOrder::relaxed)){
            m_info = format;
            m_opened.store(true, MemoryOrder::release);
        }
        else if(format.frameCount != m_info.frameCount || format.sampleRate != m_info.sampleRate || format.channels != m_info.channels)
            return MakeUnexpected(AudioError::InvalidStream);
    }

    const u64 begin = m_consumed.load(MemoryOrder::acquire);
    const b8 prime = request != m_bufferGeneration.load(MemoryOrder::relaxed);
    const u64 frames = m_info.frameCount;
    if(prime && begin >= frames)
        return MakeUnexpected(AudioError::InvalidVoiceParameters);

    const u64 published = m_published.load(MemoryOrder::relaxed);
    const u64 first = prime ? begin : Max(begin, published);
    const u64 oldest = prime || begin > published || frames > m_capacity ? first : first - m_cachedFrames;
    const u64 capacity = prime ? m_prebuffer : m_capacity;
    const u64 end = m_looping.load(MemoryOrder::acquire) ? begin + capacity : begin + Min(capacity, frames - begin % frames);
    u64 write = first;
    while(write < end){
        if(m_seekGeneration.load(MemoryOrder::acquire) != request)
            return {};
        const u64 filled = Min<u64>(write - oldest, m_capacity);
        const u64 target = write % m_capacity;
        const u64 contiguous = Min(end - write, m_capacity - target);
        if(filled >= frames){
            const u64 repeat = filled - filled % frames;
            if(repeat == m_capacity){
                write = end;
                break;
            }
            const u64 previous = (write - repeat) % m_capacity;
            const u64 copy = Min(contiguous, Min(repeat, m_capacity - previous));
            const usize count = static_cast<usize>(copy) * m_info.channels;
            const Span<const f32> source = m_samples.subspan(previous * m_info.channels, count);
            const Span<f32> destination = m_samples.subspan(target * m_info.channels, count);
            if(previous > target && previous - target < copy){
                for(usize i = 0u; i < count; ++i)
                    destination[i] = source[i];
            }
            else
                FOUNDATION_MEMCPY(destination.data(), destination.size_bytes(), source.data(), source.size_bytes());
            write += copy;
            continue;
        }

        const u32 count = static_cast<u32>(Min(contiguous, Min(frames - filled, frames - write % frames)));
        const Span<f32> destination = m_samples.subspan(target * m_info.channels, static_cast<usize>(count) * m_info.channels);
        if(const auto read = m_decoder.readFrames(static_cast<u32>(write % frames), destination); !read)
            return MakeUnexpected(read.error());
        write += count;
    }
    m_cachedFrames = static_cast<u32>(Min<u64>(write - oldest, m_capacity));
    m_published.store(write, MemoryOrder::release);
    return {};
}

u32 AudioStreamLane::availableFrames()const noexcept NWB_AUDIO_NONBLOCKING{
    if(m_bufferGeneration.load(MemoryOrder::acquire) != m_seekGeneration.load(MemoryOrder::relaxed))
        return s_PendingBuffer;
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    const u64 end = m_published.load(MemoryOrder::acquire);
    return end > begin ? static_cast<u32>(end - begin) : 0u;
}

void AudioStreamLane::seek(const u32 frame)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 request = m_seekGeneration.load(MemoryOrder::relaxed);
    if(m_bufferGeneration.load(MemoryOrder::acquire) == request && m_error.load(MemoryOrder::acquire) == AudioError::None){
        const u64 begin = m_consumed.load(MemoryOrder::relaxed);
        const u64 end = m_published.load(MemoryOrder::acquire);
        const u64 frames = m_info.frameCount;
        const u64 distance = (frame + frames - begin % frames) % frames;
        if(begin < end && distance < end - begin){
            m_consumed.store(begin + distance, MemoryOrder::release);
            return;
        }
    }

    m_consumed.store(frame, MemoryOrder::release);
    m_seekGeneration.store(request + 1u, MemoryOrder::release);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioStreamingPool::RequiredBytes(const AudioStreamingConfig& config){
    if(config.maxStreams == 0u || config.maxStreams > __hidden_audio_streaming::s_MaxStreams)
        return 0u;
    if(config.bufferFrames < 2u || config.bufferFrames > __hidden_audio_streaming::s_MaxBufferFrames || config.prebufferFrames > config.bufferFrames)
        return 0u;

    const usize lanes = Alloc::PersistentArena::StructureAlignedSize(sizeof(AudioStreamLane) * config.maxStreams, alignof(AudioStreamLane));
    const usize samples = Alloc::PersistentArena::StructureAlignedSize(sizeof(f32) * config.maxStreams * config.bufferFrames * s_AudioChannels, alignof(f32));
    return lanes + samples;
}

AudioStreamingPool::~AudioStreamingPool()noexcept{
    release();
}

Expected<void, AudioError::Enum> AudioStreamingPool::prepare(const AudioStreamingConfig& config){
    if(m_arena)
        return MakeUnexpected(AudioError::AlreadyRunning);
    const usize required = RequiredBytes(config);
    if(!required)
        return MakeUnexpected(AudioError::InvalidStreamingConfig);
    if(required > config.memoryBudgetBytes)
        return MakeUnexpected(AudioError::StreamingBudgetExceeded);

    m_arena.emplace(__hidden_audio_streaming::s_Arena, required);
    ScopeExit rollback([this]()noexcept{ release(); });

    const usize stride = static_cast<usize>(config.bufferFrames) * s_AudioChannels;
    m_lanes = MakePersistentUnique<AudioStreamLane[]>(*m_arena, config.maxStreams);
    m_samples = MakePersistentUnique<f32[]>(*m_arena, config.maxStreams * stride);
    if(!m_lanes || !m_samples)
        return MakeUnexpected(AudioError::OutOfMemory);
    for(u32 i = 0u; i < config.maxStreams; ++i){
        AudioStreamLane& lane = m_lanes[i];
        lane.m_gate = MakeRefCount<AudioStreamLane::Gate>();
        if(!lane.m_gate)
            return MakeUnexpected(AudioError::OutOfMemory);
        lane.m_capacity = config.bufferFrames;
        lane.m_prebuffer = config.prebufferFrames == 0u ? config.bufferFrames : config.prebufferFrames;
        lane.m_samples = { m_samples.get() + i * stride, stride };
    }
    m_capacity = config.maxStreams;
    rollback.release();
    return {};
}

void AudioStreamingPool::reset()noexcept{
    for(u32 i = 0u; i < m_capacity; ++i){
        m_lanes[i].cancelRead(true);
        m_lanes[i].m_owner = Limit<u16>::s_Max;
        m_lanes[i].m_waiting = {};
    }
}

void AudioStreamingPool::release()noexcept{
    reset();
    m_capacity = 0u;
    m_samples.reset();
    m_lanes.reset();
    m_arena.reset();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

