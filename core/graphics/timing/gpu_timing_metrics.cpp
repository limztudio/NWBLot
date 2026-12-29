// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "gpu_timing_metrics.h"

#include <global/algorithm.h>
#include <global/assert.h>
#include <global/overflow.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_timing_metrics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr usize s_TimestampEventsPerEnvelope = 2u;
static constexpr usize s_MinOverlappingQueueCount = 2u;

struct TimestampEvent{
    u64 ticks = 0u;
    b8 begins = false;
};

using TimestampRangeVector = Vector<GpuComparableTimestampRange, Alloc::ScratchArena>;
using TimestampEventVector = Vector<TimestampEvent, Alloc::ScratchArena>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 LessTimestampRange(const GpuComparableTimestampRange& lhs, const GpuComparableTimestampRange& rhs)noexcept{
    if(lhs.physicalQueue.deviceGeneration != rhs.physicalQueue.deviceGeneration)
        return lhs.physicalQueue.deviceGeneration < rhs.physicalQueue.deviceGeneration;
    if(lhs.physicalQueue.index != rhs.physicalQueue.index)
        return lhs.physicalQueue.index < rhs.physicalQueue.index;
    if(lhs.beginTicks != rhs.beginTicks)
        return lhs.beginTicks < rhs.beginTicks;
    return lhs.endTicks < rhs.endTicks;
}

[[nodiscard]] static b8 LessTimestampEvent(const TimestampEvent& lhs, const TimestampEvent& rhs)noexcept{
    return lhs.ticks < rhs.ticks;
}

[[nodiscard]] static i64 SignedModularOffset(const u64 tick, const u64 anchor, const u64 mask, const u64 modulus, const u64 halfModulus)noexcept{
    const u64 delta = (tick - anchor) & mask;
    return delta < halfModulus ? static_cast<i64>(delta) : -static_cast<i64>(modulus - delta);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<u64> TryComputeGpuTimestampOverlap(const GpuComparableTimestampRange& first, const GpuComparableTimestampRange& second)noexcept{
    if(!first.valid() || !second.valid() || first.physicalQueue.deviceGeneration != second.physicalQueue.deviceGeneration || first.secondsPerTick != second.secondsPerTick || first.timestampValidBits != second.timestampValidBits)
        return MakeUnexpected(Failure{});

    if(first.timestampValidBits == TimerQueryResult::s_FullWidthBits){
        const u64 overlapBegin = Max(first.beginTicks, second.beginTicks);
        const u64 overlapEnd = Min(first.endTicks, second.endTicks);
        return overlapEnd > overlapBegin ? overlapEnd - overlapBegin : 0u;
    }

    const u32 validBits = first.timestampValidBits;
    const u64 mask = (static_cast<u64>(1u) << validBits) - 1u;
    const u64 modulus = static_cast<u64>(1u) << validBits;
    const u64 halfModulus = static_cast<u64>(1u) << (validBits - 1u);
    const u64 firstSpan = first.endTicks - first.beginTicks;
    const u64 secondSpan = second.endTicks - second.beginTicks;
    if(firstSpan >= halfModulus || secondSpan >= halfModulus)
        return MakeUnexpected(Failure{});

    const i64 b1 = __hidden_gpu_timing_metrics::SignedModularOffset(second.beginTicks, first.beginTicks, mask, modulus, halfModulus);
    const i64 e0 = static_cast<i64>(firstSpan);
    const i64 e1 = b1 + static_cast<i64>(secondSpan);
    const i64 minOff = Min<i64>(0, b1);
    const i64 maxOff = Max<i64>(e0, e1);
    if(static_cast<u64>(maxOff) - static_cast<u64>(minOff) >= halfModulus)
        return MakeUnexpected(Failure{});

    const u64 minU = static_cast<u64>(minOff);
    const u64 nb0 = 0u - minU;
    const u64 ne0 = static_cast<u64>(e0) - minU;
    const u64 nb1 = static_cast<u64>(b1) - minU;
    const u64 ne1 = static_cast<u64>(e1) - minU;
    const u64 overlapBegin = Max(nb0, nb1);
    const u64 overlapEnd = Min(ne0, ne1);
    return overlapEnd > overlapBegin ? overlapEnd - overlapBegin : 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuPacketEnvelopeMetrics> TryAggregateGpuPacketEnvelopeMetrics(const Span<const GpuComparableTimestampRange> packetEnvelopes, Alloc::ScratchArena& scratchArena, GpuQueuePacketEnvelopeMetricsVector& outQueueMetrics){
    using namespace __hidden_gpu_timing_metrics;

    const auto reject = [&]()noexcept{
        outQueueMetrics.clear();
        return MakeUnexpected(Failure{});
    };
    GpuPacketEnvelopeMetrics metrics;
    outQueueMetrics.clear();

    const usize packetEnvelopeCount = packetEnvelopes.size();
    if(packetEnvelopeCount == 0u || packetEnvelopeCount > static_cast<usize>(Limit<u16>::s_Max))
        return MakeUnexpected(Failure{});
    const GpuComparableTimestampRange* const packetEnvelopeData = packetEnvelopes.data();
    if(!packetEnvelopeData)
        return MakeUnexpected(Failure{});
    const auto eventCapacity = TryMultiply<usize>(packetEnvelopeCount, s_TimestampEventsPerEnvelope);
    if(!eventCapacity)
        return MakeUnexpected(Failure{});

    const usize queueCapacity = packetEnvelopeCount;
    TimestampRangeVector sortedRanges{scratchArena};
    TimestampEventVector events{scratchArena};
    if(packetEnvelopeCount > sortedRanges.max_size() || queueCapacity > outQueueMetrics.max_size() || *eventCapacity > events.max_size())
        return MakeUnexpected(Failure{});

    outQueueMetrics.reserve(queueCapacity);
    sortedRanges.reserve(packetEnvelopeCount);
    events.reserve(*eventCapacity);

    const f64 secondsPerTick = packetEnvelopeData[0u].secondsPerTick;
    const u16 deviceGeneration = packetEnvelopeData[0u].physicalQueue.deviceGeneration;
    const u32 timestampValidBits = packetEnvelopeData[0u].timestampValidBits;
    if(timestampValidBits == TimerQueryResult::s_FullWidthBits){
        for(usize envelopeIndex = 0u; envelopeIndex < packetEnvelopeCount; ++envelopeIndex){
            const GpuComparableTimestampRange& range = packetEnvelopeData[envelopeIndex];
            if(!range.valid() || range.secondsPerTick != secondsPerTick || range.physicalQueue.deviceGeneration != deviceGeneration || range.timestampValidBits != timestampValidBits)
                return reject();
            sortedRanges.push_back(range);
        }
    }
    else{
        const u64 mask = (static_cast<u64>(1u) << timestampValidBits) - 1u;
        const u64 modulus = static_cast<u64>(1u) << timestampValidBits;
        const u64 halfModulus = static_cast<u64>(1u) << (timestampValidBits - 1u);
        const u64 anchor = packetEnvelopeData[0u].beginTicks;
        i64 minOff = 0;
        i64 maxOff = 0;
        for(usize envelopeIndex = 0u; envelopeIndex < packetEnvelopeCount; ++envelopeIndex){
            const GpuComparableTimestampRange& range = packetEnvelopeData[envelopeIndex];
            if(!range.valid() || range.secondsPerTick != secondsPerTick || range.physicalQueue.deviceGeneration != deviceGeneration || range.timestampValidBits != timestampValidBits)
                return reject();
            const u64 span = range.endTicks - range.beginTicks;
            if(span >= halfModulus)
                return reject();
            const i64 bOff = SignedModularOffset(range.beginTicks, anchor, mask, modulus, halfModulus);
            const i64 eOff = bOff + static_cast<i64>(span);
            if(envelopeIndex == 0u){
                minOff = bOff;
                maxOff = eOff;
            }
            else{
                minOff = Min<i64>(minOff, bOff);
                maxOff = Max<i64>(maxOff, eOff);
            }
        }
        if(static_cast<u64>(maxOff) - static_cast<u64>(minOff) >= halfModulus)
            return reject();
        const u64 minU = static_cast<u64>(minOff);
        for(usize envelopeIndex = 0u; envelopeIndex < packetEnvelopeCount; ++envelopeIndex){
            GpuComparableTimestampRange normalized = packetEnvelopeData[envelopeIndex];
            const u64 span = normalized.endTicks - normalized.beginTicks;
            const i64 bOff = SignedModularOffset(normalized.beginTicks, anchor, mask, modulus, halfModulus);
            const u64 shiftedBegin = static_cast<u64>(bOff) - minU;
            normalized.beginTicks = shiftedBegin;
            normalized.endTicks = shiftedBegin + span;
            sortedRanges.push_back(normalized);
        }
    }
    Sort(sortedRanges.begin(), sortedRanges.end(), LessTimestampRange);

    usize rangeIndex = 0u;
    while(rangeIndex < sortedRanges.size()){
        const GpuPhysicalQueueId physicalQueue = sortedRanges[rangeIndex].physicalQueue;
        GpuQueuePacketEnvelopeMetrics queueMetrics{ .physicalQueue = physicalQueue };
        b8 hasMergedRange = false;
        u64 mergedBegin = 0u;
        u64 mergedEnd = 0u;

        while(rangeIndex < sortedRanges.size() && sortedRanges[rangeIndex].physicalQueue == physicalQueue){
            const GpuComparableTimestampRange& range = sortedRanges[rangeIndex];
            ++rangeIndex;
            if(range.beginTicks == range.endTicks)
                continue;

            if(!hasMergedRange){
                mergedBegin = range.beginTicks;
                mergedEnd = range.endTicks;
                hasMergedRange = true;
                continue;
            }
            if(range.beginTicks <= mergedEnd){
                mergedEnd = Max(mergedEnd, range.endTicks);
                continue;
            }

            const u64 idleTicks = range.beginTicks - mergedEnd;
            FOUNDATION_ASSERT(!AddOverflows<u64>(queueMetrics.internalIdleTicks, idleTicks));
            queueMetrics.internalIdleTicks += idleTicks;
            events.push_back(TimestampEvent{ .ticks = mergedBegin, .begins = true });
            events.push_back(TimestampEvent{ .ticks = mergedEnd, .begins = false });
            mergedBegin = range.beginTicks;
            mergedEnd = range.endTicks;
        }

        if(hasMergedRange){
            events.push_back(TimestampEvent{ .ticks = mergedBegin, .begins = true });
            events.push_back(TimestampEvent{ .ticks = mergedEnd, .begins = false });
        }
        outQueueMetrics.push_back(queueMetrics);
    }

    Sort(events.begin(), events.end(), LessTimestampEvent);
    u64 overlapTicks = 0u;
    u64 previousTicks = events.empty() ? 0u : events.front().ticks;
    usize activeQueueCount = 0u;
    usize eventIndex = 0u;
    while(eventIndex < events.size()){
        const u64 eventTicks = events[eventIndex].ticks;
        if(activeQueueCount >= s_MinOverlappingQueueCount){
            const u64 intervalTicks = eventTicks - previousTicks;
            FOUNDATION_ASSERT(!AddOverflows<u64>(overlapTicks, intervalTicks));
            overlapTicks += intervalTicks;
        }

        usize beginCount = 0u;
        usize endCount = 0u;
        while(eventIndex < events.size() && events[eventIndex].ticks == eventTicks){
            if(events[eventIndex].begins){
                FOUNDATION_ASSERT(!AddOverflows<usize>(beginCount, usize{ 1u }));
                ++beginCount;
            }
            else{
                FOUNDATION_ASSERT(!AddOverflows<usize>(endCount, usize{ 1u }));
                ++endCount;
            }
            ++eventIndex;
        }

        FOUNDATION_ASSERT(endCount <= activeQueueCount);
        activeQueueCount -= endCount;
        FOUNDATION_ASSERT(!AddOverflows<usize>(activeQueueCount, beginCount));
        activeQueueCount += beginCount;
        previousTicks = eventTicks;
    }
    FOUNDATION_ASSERT(activeQueueCount == 0u);

    metrics.secondsPerTick = secondsPerTick;
    metrics.queueOverlapTicks = overlapTicks;
    return metrics;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

