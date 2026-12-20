// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "system.h"

#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ECSDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ViewTupleAccess{
    template<usize I, typename... Ts>
    static Span<const EntityID> EntityVector(const Tuple<ComponentPool<Ts>*...>& pools)noexcept{
        return MakeNotNull(Get<I>(pools))->m_dense;
    }

    template<usize I, typename... Ts>
    static FOUNDATION_INLINE auto MakeSlice(const Tuple<ComponentPool<Ts>*...>& pools)noexcept{
        auto& pool = *MakeNotNull(Get<I>(pools));
        using CompT = RemovePointer_T<decltype(pool.m_components.data())>;
        if constexpr(ECSDetail::s_IsMultiComponent<CompT>)
            return PoolSlice<CompT>{ nullptr, 0u, pool.m_components.data() };
        else
            return PoolSlice<CompT>{ pool.m_sparse.data(), pool.m_sparse.size(), pool.m_components.data() };
    }

    template<usize I, typename... Ts>
    static FOUNDATION_INLINE SparsePoolView MakeSparseView(const Tuple<ComponentPool<Ts>*...>& pools)noexcept{
        auto& pool = *MakeNotNull(Get<I>(pools));
        using CompT = RemovePointer_T<decltype(pool.m_components.data())>;
        if constexpr(ECSDetail::s_IsMultiComponent<CompT>)
            return SparsePoolView{ nullptr, 0u };
        else
            return SparsePoolView{ pool.m_sparse.data(), pool.m_sparse.size() };
    }

    template<usize I, typename... Ts>
    static FOUNDATION_INLINE ComponentInstanceId InstanceIdAtDense(const Tuple<ComponentPool<Ts>*...>& pools, const usize denseIndex)noexcept{
        auto& pool = *MakeNotNull(Get<I>(pools));
        using CompT = RemovePointer_T<decltype(pool.m_components.data())>;
        if constexpr(ECSDetail::s_IsMultiComponent<CompT>)
            return pool.instanceIdAtDense(denseIndex);
        else
            return s_InvalidComponentInstanceId;
    }
};


struct ViewSentinel{};


template<usize Count>
inline void SortProbeOrderAscending(Array<usize, Count>& order, const usize anchorPoolIndex, const Array<usize, Count>& poolSizes)noexcept{
    for(usize slot = 0u, write = 0u; slot < Count; ++slot){
        if(slot != anchorPoolIndex){
            order[write] = slot;
            ++write;
        }
    }
    const usize probeCount = Count - 1u;
    for(usize i = 1u; i < probeCount; ++i){
        const usize key = order[i];
        const usize keySize = poolSizes[key];
        usize j = i;
        while(j > 0u && poolSizes[order[j - 1u]] > keySize){
            order[j] = order[j - 1u];
            --j;
        }
        order[j] = key;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename... Ts>
struct ViewIterator{
    using ComponentTuple = Tuple<ComponentPool<Ts>*...>;
    using SliceTuple = Tuple<PoolSlice<Ts>...>;
    using ValueTuple = Tuple<EntityID, Ts&...>;


public:
    SliceTuple slices{};
    Array<SparsePoolView, sizeof...(Ts)> sparseViews{};
    Array<usize, sizeof...(Ts)> probeOrder{};
    const EntityID* anchorData = nullptr;
    const u64* entityMasks = nullptr;
    usize entityMaskCount = 0u;
    u64 requiredMask = 0u;
    usize anchorPoolIndex = 0u;
    usize index = 0u;
    usize count = 0u;
    Array<u32, sizeof...(Ts)> denseIndices{};
    EntityID entity = s_InvalidEntityId;


public:
    ViewIterator(
        const ComponentTuple& poolsValue,
        const Array<usize, sizeof...(Ts)>& poolSizesValue,
        const Span<const EntityID> anchorEntitiesValue,
        usize anchorPoolIndexValue,
        usize indexValue,
        usize countValue,
        b8 validValue,
        const u64* entityMasksValue = nullptr,
        usize entityMaskCountValue = 0u,
        u64 requiredMaskValue = 0u
    )noexcept
        : anchorData(anchorEntitiesValue.data())
        , entityMasks(entityMasksValue)
        , entityMaskCount(entityMaskCountValue)
        , requiredMask(requiredMaskValue)
        , anchorPoolIndex(anchorPoolIndexValue)
        , index(indexValue)
        , count(countValue)
    {
        if(validValue && index < count){
            initSlices(poolsValue, IndexSequenceFor<Ts...>{});
            if constexpr(sizeof...(Ts) >= 3u)
                SortProbeOrderAscending<sizeof...(Ts)>(probeOrder, anchorPoolIndex, poolSizesValue);
            skipInvalid();
        }
        else{
            index = count;
        }
    }


public:
    ValueTuple operator*()const noexcept{
        return deref(IndexSequenceFor<Ts...>{});
    }

    ViewIterator& operator++()noexcept{
        ++index;
        skipInvalid();
        return *this;
    }


public:
    template<usize... Is>
    FOUNDATION_INLINE void initSlices(const ComponentTuple& poolsValue, IndexSequence<Is...>)noexcept{
        slices = MakeTuple(ViewTupleAccess::MakeSlice<Is>(poolsValue)...);
        sparseViews = Array<SparsePoolView, sizeof...(Ts)>{ ViewTupleAccess::MakeSparseView<Is>(poolsValue)... };
    }

    FOUNDATION_INLINE void skipInvalid()noexcept{
        const b8 useMask = entityMasks != nullptr && requiredMask != 0u;
        while(index < count){
            const EntityID entityId = anchorData[index];
            if(useMask){
                const usize entityIndex = static_cast<usize>(entityId.index());
                if(entityIndex >= entityMaskCount || (entityMasks[entityIndex] & requiredMask) != requiredMask){
                    ++index;
                    continue;
                }
                for(usize k = 0u; k < sizeof...(Ts) - 1u; ++k){
                    const usize slot = probeOrder[k];
                    denseIndices[slot] = sparseViews[slot].denseIndexUnchecked(entityIndex);
                }
                denseIndices[anchorPoolIndex] = static_cast<u32>(index);
                entity = entityId;
                return;
            }
            b8 matched = true;
            for(usize k = 0u; k < sizeof...(Ts) - 1u; ++k){
                const usize slot = probeOrder[k];
                const u32 d = sparseViews[slot].findDenseIndex(entityId);
                if(d == s_InvalidDenseIndex){
                    matched = false;
                    break;
                }
                denseIndices[slot] = d;
            }
            if(matched){
                denseIndices[anchorPoolIndex] = static_cast<u32>(index);
                entity = entityId;
                return;
            }
            ++index;
        }

        entity = s_InvalidEntityId;
    }


    template<usize... Is>
    FOUNDATION_INLINE ValueTuple deref(IndexSequence<Is...>)const noexcept{
        return ::ForwardAsTuple(entity, Get<Is>(slices).components[denseIndices[Is]]...);
    }
};

template<typename T0>
struct ViewIterator<T0>{
    using ComponentTuple = Tuple<ComponentPool<T0>*>;
    using ValueTuple = Tuple<EntityID, T0&>;


public:
    const EntityID* anchorData = nullptr;
    T0* components = nullptr;
    usize index = 0u;
    usize count = 0u;


public:
    ViewIterator(
        const ComponentTuple& poolsValue,
        const Array<usize, 1u>&,
        const Span<const EntityID> anchorEntitiesValue,
        usize,
        usize indexValue,
        usize countValue,
        b8 validValue,
        const u64* = nullptr,
        usize = 0u,
        u64 = 0u
    )noexcept
        : anchorData(anchorEntitiesValue.data())
        , index(validValue && indexValue < countValue ? indexValue : countValue)
        , count(countValue)
    {
        if(validValue && index < count)
            components = ViewTupleAccess::MakeSlice<0u>(poolsValue).components;
    }


public:
    ValueTuple operator*()const noexcept{
        return ValueTuple(anchorData[index], components[index]);
    }

    ViewIterator& operator++()noexcept{
        ++index;
        return *this;
    }
};

template<typename T0, typename T1>
struct ViewIterator<T0, T1>{
    using ComponentTuple = Tuple<ComponentPool<T0>*, ComponentPool<T1>*>;
    using ValueTuple = Tuple<EntityID, T0&, T1&>;


public:
    PoolSlice<T0> s0{};
    PoolSlice<T1> s1{};
    const EntityID* anchorData = nullptr;
    usize index = 0u;
    usize count = 0u;
    EntityID entity = s_InvalidEntityId;
    u32 otherDense = 0u;
    b8 anchorIsFirst = true;


public:
    ViewIterator(
        const ComponentTuple& poolsValue,
        const Array<usize, 2u>&,
        const Span<const EntityID> anchorEntitiesValue,
        usize anchorPoolIndexValue,
        usize indexValue,
        usize countValue,
        b8 validValue,
        const u64* = nullptr,
        usize = 0u,
        u64 = 0u
    )noexcept
        : anchorData(anchorEntitiesValue.data())
        , index(indexValue)
        , count(countValue)
        , anchorIsFirst(anchorPoolIndexValue == 0u)
    {
        if(validValue && index < count){
            s0 = ViewTupleAccess::MakeSlice<0u>(poolsValue);
            s1 = ViewTupleAccess::MakeSlice<1u>(poolsValue);
            skipInvalid();
        }
        else{
            index = count;
        }
    }


public:
    ValueTuple operator*()const noexcept{
        if(anchorIsFirst)
            return ValueTuple(entity, s0.components[index], s1.components[otherDense]);
        return ValueTuple(entity, s0.components[otherDense], s1.components[index]);
    }

    ViewIterator& operator++()noexcept{
        ++index;
        skipInvalid();
        return *this;
    }


public:
    FOUNDATION_INLINE void skipInvalid()noexcept{
        if(anchorIsFirst){
            while(index < count){
                const EntityID entityId = anchorData[index];
                const u32 found = s1.findDenseIndex(entityId);
                if(found != s_InvalidDenseIndex){
                    otherDense = found;
                    entity = entityId;
                    return;
                }
                ++index;
            }
        }
        else{
            while(index < count){
                const EntityID entityId = anchorData[index];
                const u32 found = s0.findDenseIndex(entityId);
                if(found != s_InvalidDenseIndex){
                    otherDense = found;
                    entity = entityId;
                    return;
                }
                ++index;
            }
        }
        entity = s_InvalidEntityId;
    }
};
template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator==(const ViewIterator<Ts...>& a, const ViewIterator<Ts...>& b)noexcept{ return a.index == b.index; }

template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator!=(const ViewIterator<Ts...>& a, const ViewIterator<Ts...>& b)noexcept{ return a.index != b.index; }

template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator==(const ViewIterator<Ts...>& it, ViewSentinel)noexcept{ return it.index >= it.count; }

template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator!=(const ViewIterator<Ts...>& it, ViewSentinel)noexcept{ return it.index < it.count; }

template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator==(ViewSentinel, const ViewIterator<Ts...>& it)noexcept{ return it.index >= it.count; }

template<typename... Ts>
[[nodiscard]] FOUNDATION_INLINE b8 operator!=(ViewSentinel, const ViewIterator<Ts...>& it)noexcept{ return it.index < it.count; }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename... Ts>
class View{
    static_assert(sizeof...(Ts) > 0, "View requires at least one component type");
    static constexpr usize s_MultiComponentCount = ((ECSDetail::s_IsMultiComponent<Ts> ? 1u : 0u) + ...);
    static_assert(s_MultiComponentCount <= 1u, "View supports at most one multi-instance component type");


public:
    using IteratorType = ECSDetail::ViewIterator<Ts...>;
    using SentinelType = ECSDetail::ViewSentinel;
    using ComponentTuple = Tuple<ComponentPool<Ts>*...>;


public:
    View(ComponentTuple pools)noexcept
        : m_pools(pools)
    {
        initializeAnchor();
    }

    View(ComponentTuple pools, const u64* entityMasks, usize entityMaskCount, u64 requiredMask)noexcept
        : m_pools(pools)
        , m_entityMasks(entityMasks)
        , m_entityMaskCount(entityMaskCount)
        , m_requiredMask(requiredMask)
    {
        initializeAnchor();
    }


public:
    IteratorType begin()const noexcept{
        return IteratorType(m_pools, m_poolSizes, m_anchorEntities, m_anchorPoolIndex, 0, m_count, m_valid, m_entityMasks, m_entityMaskCount, m_requiredMask);
    }

    SentinelType end()const noexcept{
        return SentinelType{};
    }

    [[nodiscard]] usize candidateCount()const noexcept{
        return m_valid ? m_count : 0u;
    }


public:
    template<typename Func>
    void eachRange(const usize first, const usize last, Func&& func)const noexcept(noexcept(DeclVal<Func&>()(DeclVal<Conditional_T<sizeof...(Ts) == 1u, const EntityID&, EntityID&>>(), DeclVal<Ts&>()...))){
        if(!m_valid || m_count == 0u || first >= m_count)
            return;
        const usize clampedLast = last < m_count ? last : m_count;
        if(first >= clampedLast)
            return;

        const auto slices = makeSlices(IndexSequenceFor<Ts...>{});
        const EntityID* const anchorData = m_anchorEntities.data();
        if constexpr(sizeof...(Ts) == 1u){
            RunAnchorLoop1Range(anchorData, first, clampedLast, slices, func);
        }
        else if constexpr(sizeof...(Ts) == 2u){
            if(m_anchorPoolIndex == 0u)
                RunAnchorLoop2Range<0u>(anchorData, first, clampedLast, slices, func);
            else
                RunAnchorLoop2Range<1u>(anchorData, first, clampedLast, slices, func);
        }
        else if constexpr(sizeof...(Ts) == 3u){
            if(hasFastMaskPrefilter())
                dispatchAnchor3Range<true>(anchorData, first, clampedLast, slices, func);
            else
                dispatchAnchor3Range<false>(anchorData, first, clampedLast, slices, func);
        }
        else{
            const auto sparseViews = makeSparseViews(IndexSequenceFor<Ts...>{});
            Array<usize, sizeof...(Ts)> probeOrder{};
            ECSDetail::SortProbeOrderAscending<sizeof...(Ts)>(probeOrder, m_anchorPoolIndex, m_poolSizes);
            if(hasFastMaskPrefilter())
                RunAnchorLoopOrderedRange<true>(anchorData, first, clampedLast, m_anchorPoolIndex, probeOrder, sparseViews, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            else
                RunAnchorLoopOrderedRange<false>(anchorData, first, clampedLast, m_anchorPoolIndex, probeOrder, sparseViews, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
        }
    }

    template<typename Func>
    void each(Func&& func)const noexcept(noexcept(DeclVal<Func&>()(DeclVal<Conditional_T<sizeof...(Ts) == 1u, const EntityID&, EntityID&>>(), DeclVal<Ts&>()...))){
        eachRange(0u, m_count, Forward<Func>(func));
    }

    template<typename Func>
    requires (s_MultiComponentCount == 1u)
    void eachWithId(Func&& func)const{
        if(!m_valid || m_count == 0u)
            return;

        const auto slices = makeSlices(IndexSequenceFor<Ts...>{});
        const EntityID* const anchorData = m_anchorEntities.data();
        if constexpr(sizeof...(Ts) == 1u){
            auto* const c0 = Get<0>(slices).components;
            for(usize i = 0u; i < m_count; ++i)
                func(anchorData[i], instanceIdAtAnchor(i), c0[i]);
        }
        else{
            const auto sparseViews = makeSparseViews(IndexSequenceFor<Ts...>{});
            Array<usize, sizeof...(Ts)> probeOrder{};
            ECSDetail::SortProbeOrderAscending<sizeof...(Ts)>(probeOrder, m_anchorPoolIndex, m_poolSizes);
            Array<u32, sizeof...(Ts)> d{};
            for(usize i = 0u; i < m_count; ++i){
                EntityID entityId = anchorData[i];
                b8 matched = true;
                for(usize k = 0u; k < sizeof...(Ts) - 1u; ++k){
                    const usize slot = probeOrder[k];
                    const u32 found = sparseViews[slot].findDenseIndex(entityId);
                    if(found == ECSDetail::s_InvalidDenseIndex){
                        matched = false;
                        break;
                    }
                    d[slot] = found;
                }
                if(!matched)
                    continue;
                d[m_anchorPoolIndex] = static_cast<u32>(i);
                invokeWithIdAndDenseIndices(entityId, instanceIdAtAnchor(i), slices, d, func, IndexSequenceFor<Ts...>{});
            }
        }
    }


private:
    [[nodiscard]] FOUNDATION_INLINE b8 hasFastMaskPrefilter()const noexcept{
        return m_entityMasks != nullptr && m_requiredMask != 0u;
    }

    template<usize... Is>
    FOUNDATION_INLINE auto makeSlices(IndexSequence<Is...>)const noexcept{
        return MakeTuple(ECSDetail::ViewTupleAccess::MakeSlice<Is>(m_pools)...);
    }

    template<usize... Is>
    FOUNDATION_INLINE Array<ECSDetail::SparsePoolView, sizeof...(Ts)> makeSparseViews(IndexSequence<Is...>)const noexcept{
        return { ECSDetail::ViewTupleAccess::MakeSparseView<Is>(m_pools)... };
    }

    template<typename SliceTupleT, typename Func>
    static FOUNDATION_INLINE void RunAnchorLoop1Range(const EntityID* const anchorData, const usize first, const usize last, const SliceTupleT& slices, Func& func)noexcept(noexcept(DeclVal<Func&>()(DeclVal<const EntityID&>(), DeclVal<Ts&>()...))){
        auto* const c0 = Get<0>(slices).components;
        for(usize i = first; i < last; ++i)
            func(anchorData[i], c0[i]);
    }

    template<usize AnchorIdx, typename SliceTupleT, typename Func>
    static FOUNDATION_INLINE void RunAnchorLoop2Range(const EntityID* const anchorData, const usize first, const usize last, const SliceTupleT& slices, Func& func)noexcept(noexcept(DeclVal<Func&>()(DeclVal<EntityID&>(), DeclVal<Ts&>()...))){
        constexpr usize OtherIdx = 1u - AnchorIdx;
        auto* const cAnchor = Get<AnchorIdx>(slices).components;
        const auto& sOther = Get<OtherIdx>(slices);
        for(usize i = first; i < last; ++i){
            EntityID entityId = anchorData[i];
            const u32 otherDense = sOther.findDenseIndex(entityId);
            if(otherDense == ECSDetail::s_InvalidDenseIndex)
                continue;
            if constexpr(AnchorIdx == 0u)
                func(entityId, cAnchor[i], sOther.components[otherDense]);
            else
                func(entityId, sOther.components[otherDense], cAnchor[i]);
        }
    }

    template<usize AnchorIdx, usize Probe1, usize Probe2, b8 UseMask, typename SliceTupleT, typename Func>
    static void RunAnchorLoop3Range(
        const EntityID* const anchorData,
        const usize first,
        const usize last,
        const SliceTupleT& slices,
        const u64* const entityMasks,
        const usize entityMaskCount,
        const u64 requiredMask,
        Func& func
    )noexcept(noexcept(DeclVal<Func&>()(DeclVal<EntityID&>(), DeclVal<Ts&>()...))){
        const auto& s1 = Get<Probe1>(slices);
        const auto& s2 = Get<Probe2>(slices);
        auto* const c0 = Get<0>(slices).components;
        auto* const c1 = Get<1>(slices).components;
        auto* const c2 = Get<2>(slices).components;
        for(usize i = first; i < last; ++i){
            EntityID entityId = anchorData[i];
            if constexpr(UseMask){
                const usize entityIndex = static_cast<usize>(entityId.index());
                if(entityIndex >= entityMaskCount || (entityMasks[entityIndex] & requiredMask) != requiredMask)
                    continue;
                Array<u32, 3u> d{};
                d[AnchorIdx] = static_cast<u32>(i);
                d[Probe1] = s1.denseIndexUnchecked(entityIndex);
                d[Probe2] = s2.denseIndexUnchecked(entityIndex);
                func(entityId, c0[d[0]], c1[d[1]], c2[d[2]]);
                continue;
            }
            const u32 d1 = s1.findDenseIndex(entityId);
            if(d1 == ECSDetail::s_InvalidDenseIndex)
                continue;
            const u32 d2 = s2.findDenseIndex(entityId);
            if(d2 == ECSDetail::s_InvalidDenseIndex)
                continue;
            Array<u32, 3u> d{};
            d[AnchorIdx] = static_cast<u32>(i);
            d[Probe1] = d1;
            d[Probe2] = d2;
            func(entityId, c0[d[0]], c1[d[1]], c2[d[2]]);
        }
    }

    template<b8 UseMask, typename SliceTupleT, typename Func>
    void dispatchAnchor3Range(const EntityID* const anchorData, const usize first, const usize last, const SliceTupleT& slices, Func& func)const noexcept(noexcept(DeclVal<Func&>()(DeclVal<EntityID&>(), DeclVal<Ts&>()...))){
        switch(m_anchorPoolIndex){
        case 0u:
            if(m_poolSizes[1u] <= m_poolSizes[2u])
                RunAnchorLoop3Range<0u, 1u, 2u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            else
                RunAnchorLoop3Range<0u, 2u, 1u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            break;
        case 1u:
            if(m_poolSizes[0u] <= m_poolSizes[2u])
                RunAnchorLoop3Range<1u, 0u, 2u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            else
                RunAnchorLoop3Range<1u, 2u, 0u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            break;
        default:
            if(m_poolSizes[0u] <= m_poolSizes[1u])
                RunAnchorLoop3Range<2u, 0u, 1u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            else
                RunAnchorLoop3Range<2u, 1u, 0u, UseMask>(anchorData, first, last, slices, m_entityMasks, m_entityMaskCount, m_requiredMask, func);
            break;
        }
    }

    template<typename SliceTupleT, typename Func, usize... Is>
    static FOUNDATION_INLINE void InvokeWithDenseIndices(EntityID entityId, const SliceTupleT& slices, const Array<u32, sizeof...(Ts)>& d, Func& func, IndexSequence<Is...>)noexcept(noexcept(DeclVal<Func&>()(DeclVal<EntityID&>(), DeclVal<Ts&>()...))){
        func(entityId, Get<Is>(slices).components[d[Is]]...);
    }

    template<typename SliceTupleT, typename Func, usize... Is>
    static FOUNDATION_INLINE void invokeWithIdAndDenseIndices(EntityID entityId, ComponentInstanceId instanceId, const SliceTupleT& slices, const Array<u32, sizeof...(Ts)>& d, Func& func, IndexSequence<Is...>){
        func(entityId, instanceId, Get<Is>(slices).components[d[Is]]...);
    }

    [[nodiscard]] ComponentInstanceId instanceIdAtAnchor(const usize denseIndex)const noexcept{
        return instanceIdAtAnchorImpl(denseIndex, IndexSequenceFor<Ts...>{});
    }

    template<usize... Is>
    [[nodiscard]] ComponentInstanceId instanceIdAtAnchorImpl(const usize denseIndex, IndexSequence<Is...>)const noexcept{
        ComponentInstanceId result = s_InvalidComponentInstanceId;
        const b8 matched = ((Is == m_anchorPoolIndex ? (result = ECSDetail::ViewTupleAccess::InstanceIdAtDense<Is>(m_pools, denseIndex), true) : false) || ...);
        (void)matched;
        return result;
    }

    template<b8 UseMask, typename SliceTupleT, typename Func>
    static void RunAnchorLoopOrderedRange(
        const EntityID* const anchorData,
        const usize first,
        const usize last,
        const usize anchorPoolIndex,
        const Array<usize, sizeof...(Ts)>& probeOrder,
        const Array<ECSDetail::SparsePoolView, sizeof...(Ts)>& sparseViews,
        const SliceTupleT& slices,
        const u64* const entityMasks,
        const usize entityMaskCount,
        const u64 requiredMask,
        Func& func
    )noexcept(noexcept(DeclVal<Func&>()(DeclVal<EntityID&>(), DeclVal<Ts&>()...))){
        Array<u32, sizeof...(Ts)> d{};
        for(usize i = first; i < last; ++i){
            EntityID entityId = anchorData[i];
            if constexpr(UseMask){
                const usize entityIndex = static_cast<usize>(entityId.index());
                if(entityIndex >= entityMaskCount || (entityMasks[entityIndex] & requiredMask) != requiredMask)
                    continue;
                for(usize k = 0u; k < sizeof...(Ts) - 1u; ++k){
                    const usize slot = probeOrder[k];
                    d[slot] = sparseViews[slot].denseIndexUnchecked(entityIndex);
                }
                d[anchorPoolIndex] = static_cast<u32>(i);
                InvokeWithDenseIndices(entityId, slices, d, func, IndexSequenceFor<Ts...>{});
                continue;
            }
            b8 matched = true;
            for(usize k = 0u; k < sizeof...(Ts) - 1u; ++k){
                const usize slot = probeOrder[k];
                const u32 found = sparseViews[slot].findDenseIndex(entityId);
                if(found == ECSDetail::s_InvalidDenseIndex){
                    matched = false;
                    break;
                }
                d[slot] = found;
            }
            if(!matched)
                continue;
            d[anchorPoolIndex] = static_cast<u32>(i);
            InvokeWithDenseIndices(entityId, slices, d, func, IndexSequenceFor<Ts...>{});
        }
    }


    void initializeAnchor()noexcept{
        m_valid = true;
        m_anchorEntities = {};
        m_anchorPoolIndex = 0;
        m_count = Limit<usize>::s_Max;

        initializeAnchorImpl(IndexSequenceFor<Ts...>{});

        if(!m_valid || m_count == 0u){
            m_anchorEntities = {};
            m_count = 0;
        }
    }

    template<usize... Is>
    void initializeAnchorImpl(IndexSequence<Is...>)noexcept{
        (updateAnchor<Is>(), ...);
    }

    template<usize I>
    void updateAnchor()noexcept{
        auto* pool = Get<I>(m_pools);
        if(!pool){
            m_valid = false;
            return;
        }

        const usize poolSize = pool->size();
        m_poolSizes[I] = poolSize;
        if constexpr(s_MultiComponentCount == 1u){
            using CompT = typename RemovePointer_T<decltype(pool)>::ComponentType;
            if constexpr(ECSDetail::s_IsMultiComponent<CompT>){
                m_count = poolSize;
                m_anchorEntities = ECSDetail::ViewTupleAccess::EntityVector<I>(m_pools);
                m_anchorPoolIndex = I;
            }
        }
        else{
            if(poolSize < m_count){
                m_count = poolSize;
                m_anchorEntities = ECSDetail::ViewTupleAccess::EntityVector<I>(m_pools);
                m_anchorPoolIndex = I;
            }
        }
    }


private:
    ComponentTuple m_pools;
    Array<usize, sizeof...(Ts)> m_poolSizes{};
    Span<const EntityID> m_anchorEntities = {};
    const u64* m_entityMasks = nullptr;
    usize m_entityMaskCount = 0u;
    u64 m_requiredMask = 0u;
    usize m_anchorPoolIndex = 0;
    usize m_count = 0;
    b8 m_valid = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

