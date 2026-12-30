// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <memory>
#include <new>
#include <optional>
#include <tuple>
#include <utility>

#include <global/allocation_size.h>
#include <global/assert.h>
#include <global/limit.h>
#include <global/type.h>
#include <global/type_properties.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ArenaBase;

template<typename T1, typename T2>
class CompressedPair;

template<typename T>
concept LeadingArenaConstructible = requires{
    typename RemoveCVRef_T<T>::uses_leading_arena_t;
    requires IsSame_V<typename RemoveCVRef_T<T>::uses_leading_arena_t, ::ArenaBase>;
};

template<typename T>
concept ArenaLike = IsSame_V<RemoveCVRef_T<T>, ::ArenaBase> || IsBaseOf_V<::ArenaBase, RemoveCVRef_T<T>>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ContainerDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AdaptorDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct ArenaAllocatorTraits{
    static_assert(!IsConst_V<T>, "Global arena allocators forbid containers of const elements because allocator<const T> is ill-formed.");
    static_assert(!IsFunction_V<T>, "Global arena allocators forbid allocators for function elements because of [allocator.requirements].");
    static_assert(!IsReference_V<T>, "Global arena allocators forbid allocators for reference elements because of [allocator.requirements].");

    using value_type = T;

    using size_type = usize;
    using difference_type = isize;

    using pointer = T*;
    using const_pointer = const T*;

    using void_pointer = void*;
    using const_void_pointer = const void*;

    using reference = T&;
    using const_reference = const T&;

    using propagate_on_container_move_assignment = TrueType;
    using propagate_on_container_swap = TrueType;
    using is_always_equal = FalseType;
};

usize CacheLineSize()noexcept;
[[nodiscard]] usize CacheLineAllocationAlignment(usize valueAlignment)noexcept;

template<typename T>
struct IsStdPair : FalseType{};

template<typename K, typename V>
struct IsStdPair<std::pair<K, V>> : TrueType{};

template<typename T>
struct IsCompressedPair : FalseType{};

template<typename K, typename V>
struct IsCompressedPair<::CompressedPair<K, V>> : TrueType{};

template<typename T>
struct IsStdOptional : FalseType{};

template<typename V>
struct IsStdOptional<std::optional<V>> : TrueType{};

template<typename T>
struct IsMsvcDebugContainerProxy : FalseType{};

#if defined(_MSC_VER) && defined(_ITERATOR_DEBUG_LEVEL) && (_ITERATOR_DEBUG_LEVEL > 0)
template<>
struct IsMsvcDebugContainerProxy<std::_Container_proxy> : TrueType{};
#endif

template<typename TargetT, typename... TupleArgs>
[[nodiscard]] FOUNDATION_INLINE decltype(auto) AdaptTupleForArena(::ArenaBase& arena, std::tuple<TupleArgs...>&& tup){
    if constexpr(::LeadingArenaConstructible<TargetT> && IsConstructible_V<TargetT, ::ArenaBase&, TupleArgs...>)
        return std::tuple_cat(std::forward_as_tuple(arena), Move(tup));
    else if constexpr(requires{
        typename TargetT::allocator_type;
        requires IsConstructible_V<typename TargetT::allocator_type, ::ArenaBase&>;
        requires IsConstructible_V<TargetT, TupleArgs..., typename TargetT::allocator_type>;
    })
        return std::tuple_cat(Move(tup), std::make_tuple(typename TargetT::allocator_type(arena)));
    else
        return Move(tup);
}

template<typename U, typename... Args>
FOUNDATION_INLINE void ConstructInArena(::ArenaBase& arena, U* const p, Args&&... args);

template<typename K, typename V, typename KTuple, typename VTuple>
FOUNDATION_INLINE void ConstructPairPiecewiseInArena(::ArenaBase& arena, std::pair<K, V>* const p, KTuple&& kTuple, VTuple&& vTuple){
    using FirstRaw = RemoveConst_T<K>;
    using SecondRaw = RemoveConst_T<V>;
    ::new (static_cast<void*>(p)) std::pair<K, V>(
        std::piecewise_construct,
        AdaptTupleForArena<FirstRaw>(arena, Forward<KTuple>(kTuple)),
        AdaptTupleForArena<SecondRaw>(arena, Forward<VTuple>(vTuple))
    );
}

template<typename U, typename... Args>
FOUNDATION_INLINE void ConstructInArena(::ArenaBase& arena, U* const p, Args&&... args){
    if constexpr(IsStdPair<U>::value){
        if constexpr(sizeof...(Args) == 3u){
            auto allArgs = std::forward_as_tuple(Forward<Args>(args)...);
            if constexpr(IsSame_V<RemoveCVRef_T<std::tuple_element_t<0u, decltype(allArgs)>>, std::piecewise_construct_t>){
                ConstructPairPiecewiseInArena(arena, p, std::get<1u>(Move(allArgs)), std::get<2u>(Move(allArgs)));
                return;
            }
            else{
                ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
            }
        }
        else if constexpr(sizeof...(Args) == 2u){
            auto allArgs = std::forward_as_tuple(Forward<Args>(args)...);
            ConstructPairPiecewiseInArena(
                arena,
                p,
                std::forward_as_tuple(std::get<0u>(Move(allArgs))),
                std::forward_as_tuple(std::get<1u>(Move(allArgs)))
            );
        }
        else if constexpr(sizeof...(Args) == 1u){
            auto allArgs = std::forward_as_tuple(Forward<Args>(args)...);
            using SrcRef = std::tuple_element_t<0u, decltype(allArgs)>;
            if constexpr(IsStdPair<RemoveCVRef_T<SrcRef>>::value){
                decltype(auto) src = std::get<0u>(Move(allArgs));
                if constexpr(IsLValueReference_V<SrcRef>){
                    ConstructPairPiecewiseInArena(arena, p, std::forward_as_tuple(src.first), std::forward_as_tuple(src.second));
                }
                else{
                    ConstructPairPiecewiseInArena(arena, p, std::forward_as_tuple(Move(src.first)), std::forward_as_tuple(Move(src.second)));
                }
            }
            else if constexpr(IsCompressedPair<RemoveCVRef_T<SrcRef>>::value){
                decltype(auto) src = std::get<0u>(Move(allArgs));
                if constexpr(IsLValueReference_V<SrcRef>){
                    ConstructPairPiecewiseInArena(arena, p, std::forward_as_tuple(src.first()), std::forward_as_tuple(src.second()));
                }
                else{
                    ConstructPairPiecewiseInArena(arena, p, std::forward_as_tuple(Move(src.first())), std::forward_as_tuple(Move(src.second())));
                }
            }
            else{
                ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
            }
        }
        else if constexpr(sizeof...(Args) == 0u){
            ConstructPairPiecewiseInArena(arena, p, std::tuple<>{}, std::tuple<>{});
        }
        else{
            ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
        }
    }
    else if constexpr(::LeadingArenaConstructible<U> && IsConstructible_V<U, ::ArenaBase&, Args...>){
        ::new (static_cast<void*>(p)) U(arena, Forward<Args>(args)...);
    }
    else if constexpr(requires{
        typename U::allocator_type;
        requires IsConstructible_V<typename U::allocator_type, ::ArenaBase&>;
        requires IsConstructible_V<U, Args..., typename U::allocator_type>;
    }){
        ::new (static_cast<void*>(p)) U(Forward<Args>(args)..., typename U::allocator_type(arena));
    }
    else if constexpr(requires{
        typename U::container_type::allocator_type;
        requires IsConstructible_V<typename U::container_type::allocator_type, ::ArenaBase&>;
    }){
        using ContAlloc = typename U::container_type::allocator_type;
        if constexpr(sizeof...(Args) == 0u && IsConstructible_V<typename U::container_type, ContAlloc>)
            ::new (static_cast<void*>(p)) U(typename U::container_type(ContAlloc(arena)));
        else if constexpr(IsConstructible_V<U, Args..., ContAlloc>)
            ::new (static_cast<void*>(p)) U(Forward<Args>(args)..., ContAlloc(arena));
        else
            ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
    }
    else if constexpr(
        sizeof...(Args) == 1u
        && requires{
            typename U::allocator_type;
            requires IsConstructible_V<typename U::allocator_type, ::ArenaBase&>;
            requires IsConstructible_V<U, typename U::allocator_type>;
        }
    ){
        auto allArgs = std::forward_as_tuple(Forward<Args>(args)...);
        using SrcRef = std::tuple_element_t<0u, decltype(allArgs)>;
        if constexpr(IsSame_V<RemoveCVRef_T<SrcRef>, U>){
            decltype(auto) src = std::get<0u>(Move(allArgs));
            if(!IsLValueReference_V<SrcRef> && src.get_allocator().arenaPtr() == &arena){
                ::new (static_cast<void*>(p)) U(Forward<SrcRef>(src));
            }
            else{
                ::new (static_cast<void*>(p)) U(typename U::allocator_type(arena));
                if constexpr(requires{ p->reserve(src.size()); })
                    p->reserve(src.size());
                for(const auto& elem : src)
                    p->insert(elem);
            }
        }
        else{
            ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
        }
    }
    else if constexpr(IsStdOptional<U>::value && sizeof...(Args) == 1u){
        using Inner = typename U::value_type;
        auto allArgs = std::forward_as_tuple(Forward<Args>(args)...);
        using SrcRef = std::tuple_element_t<0u, decltype(allArgs)>;
        decltype(auto) src = std::get<0u>(Move(allArgs));
        if constexpr(IsSame_V<RemoveCVRef_T<SrcRef>, U>){
            if(!src.has_value()){
                ::new (static_cast<void*>(p)) U();
            }
            else if constexpr(IsLValueReference_V<SrcRef>){
                if constexpr(::LeadingArenaConstructible<Inner> && IsConstructible_V<Inner, ::ArenaBase&, const Inner&>)
                    ::new (static_cast<void*>(p)) U(std::in_place, arena, *src);
                else if constexpr(requires{ typename Inner::allocator_type; requires IsConstructible_V<typename Inner::allocator_type, ::ArenaBase&>; requires IsConstructible_V<Inner, const Inner&, typename Inner::allocator_type>; })
                    ::new (static_cast<void*>(p)) U(std::in_place, *src, typename Inner::allocator_type(arena));
                else
                    ::new (static_cast<void*>(p)) U(src);
            }
            else{
                if constexpr(::LeadingArenaConstructible<Inner> && IsConstructible_V<Inner, ::ArenaBase&, Inner&&>)
                    ::new (static_cast<void*>(p)) U(std::in_place, arena, Move(*src));
                else if constexpr(requires{ typename Inner::allocator_type; requires IsConstructible_V<typename Inner::allocator_type, ::ArenaBase&>; requires IsConstructible_V<Inner, Inner&&, typename Inner::allocator_type>; })
                    ::new (static_cast<void*>(p)) U(std::in_place, Move(*src), typename Inner::allocator_type(arena));
                else
                    ::new (static_cast<void*>(p)) U(Move(src));
            }
        }
        else if constexpr(!IsSame_V<RemoveCVRef_T<SrcRef>, std::nullopt_t> && ::LeadingArenaConstructible<Inner> && IsConstructible_V<Inner, ::ArenaBase&, SrcRef>){
            ::new (static_cast<void*>(p)) U(std::in_place, arena, Forward<SrcRef>(src));
        }
        else if constexpr(
            !IsSame_V<RemoveCVRef_T<SrcRef>, std::nullopt_t>
            && requires{
                typename Inner::allocator_type;
                requires IsConstructible_V<typename Inner::allocator_type, ::ArenaBase&>;
                requires IsConstructible_V<Inner, SrcRef, typename Inner::allocator_type>;
            }
        ){
            ::new (static_cast<void*>(p)) U(std::in_place, Forward<SrcRef>(src), typename Inner::allocator_type(arena));
        }
        else{
            ::new (static_cast<void*>(p)) U(Forward<SrcRef>(src));
        }
    }
    else{
        ::new (static_cast<void*>(p)) U(Forward<Args>(args)...);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename ArenaT, typename Derived>
class ArenaAllocatorBase : public ArenaAllocatorTraits<T>{
public:
    using Base = ArenaAllocatorTraits<T>;
    using value_type = typename Base::value_type;
    using size_type = typename Base::size_type;
    using pointer = typename Base::pointer;


public:
    constexpr ArenaAllocatorBase()noexcept
        : m_arena(nullptr)
    {}
    constexpr ArenaAllocatorBase(ArenaT& arena)noexcept
        : m_arena(&arena)
    {}
    constexpr ArenaAllocatorBase(const ArenaAllocatorBase&)noexcept = default;
    constexpr ~ArenaAllocatorBase()noexcept = default;


protected:
    explicit constexpr ArenaAllocatorBase(ArenaT* const arena)noexcept
        : m_arena(arena)
    {}


public:
    constexpr ArenaAllocatorBase& operator=(const ArenaAllocatorBase&)noexcept = default;


public:
    constexpr void deallocate(pointer const buffer, const size_type count)noexcept{
        FOUNDATION_ASSERT_MSG((buffer != nullptr || count == 0), FOUNDATION_TEXT("null pointer cannot point to a block of non-zero size"));
        if(buffer == nullptr)
            return;

        FOUNDATION_ASSERT_MSG(m_arena != nullptr, FOUNDATION_TEXT("ArenaAllocator cannot deallocate without an arena"));
        if(m_arena == nullptr)
            return;

#if defined(_MSC_VER) && defined(_ITERATOR_DEBUG_LEVEL) && (_ITERATOR_DEBUG_LEVEL > 0)
        if constexpr(AdaptorDetail::IsMsvcDebugContainerProxy<value_type>::value){
            std::allocator<value_type>{}.deallocate(buffer, count);
            return;
        }
#endif

        const size_type bytes = sizeof(value_type) * count;
        m_arena->deallocate(buffer, Derived::Alignment(), bytes);
    }

    [[nodiscard]] constexpr pointer allocate(const size_type count){
        const size_type bytes = SizeOf<sizeof(value_type)>(count);
        if(bytes == 0u)
            return nullptr;

        FOUNDATION_ASSERT_MSG(m_arena != nullptr, FOUNDATION_TEXT("ArenaAllocator cannot allocate without an arena"));
        if(m_arena == nullptr)
            throw AllocationException{};

#if defined(_MSC_VER) && defined(_ITERATOR_DEBUG_LEVEL) && (_ITERATOR_DEBUG_LEVEL > 0)
        if constexpr(AdaptorDetail::IsMsvcDebugContainerProxy<value_type>::value)
            return std::allocator<value_type>{}.allocate(count);
#endif

        pointer const output = static_cast<pointer>(m_arena->allocate(Derived::Alignment(), bytes));
        if(output == nullptr)
            throw AllocationException{};

        return output;
    }

    [[nodiscard]] ArenaT& arena()const noexcept{
        FOUNDATION_ASSERT_MSG(m_arena != nullptr, FOUNDATION_TEXT("ArenaAllocator has no arena"));
        return *m_arena;
    }

    [[nodiscard]] constexpr ArenaT* arenaPtr()const noexcept{ return m_arena; }

    template<typename U, typename... Args>
        requires (IsSame_V<ArenaT, ::ArenaBase> || IsBaseOf_V<::ArenaBase, ArenaT>)
    FOUNDATION_INLINE void construct(U* const p, Args&&... args){
        FOUNDATION_ASSERT_MSG(m_arena != nullptr, FOUNDATION_TEXT("ArenaAllocator cannot construct without an arena"));
        AdaptorDetail::ConstructInArena(static_cast<::ArenaBase&>(*m_arena), p, Forward<Args>(args)...);
    }


protected:
    ArenaT* m_arena;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename ArenaT>
class ArenaAllocator : public AdaptorDetail::ArenaAllocatorBase<T, ArenaT, ArenaAllocator<T, ArenaT>>{
    template<typename U, typename A>
    friend class ArenaAllocator;


public:
    using Base = AdaptorDetail::ArenaAllocatorBase<T, ArenaT, ArenaAllocator<T, ArenaT>>;
    using value_type = typename Base::value_type;
    using size_type = typename Base::size_type;
    using pointer = typename Base::pointer;


public:
    template<typename U>
    struct rebind{
        using other = ArenaAllocator<U, ArenaT>;
    };


public:
    using Base::Base;


public:
    [[nodiscard]] static constexpr size_type Alignment()noexcept{
        return static_cast<size_type>(alignof(value_type));
    }


public:
    constexpr ArenaAllocator()noexcept = default;
    constexpr ArenaAllocator(const ArenaAllocator&)noexcept = default;
    constexpr ~ArenaAllocator()noexcept = default;


public:
    constexpr ArenaAllocator& operator=(const ArenaAllocator&)noexcept = default;


public:
    template<typename U>
    constexpr ArenaAllocator(const ArenaAllocator<U, ArenaT>& other)noexcept
        : Base(other.arenaPtr())
    {}
};

template<typename T, typename U, typename ArenaT>
inline b8 operator==(const ArenaAllocator<T, ArenaT>& lhs, const ArenaAllocator<U, ArenaT>& rhs)noexcept{
    return lhs.arenaPtr() == rhs.arenaPtr();
}

template<typename T, typename U, typename ArenaT>
inline b8 operator!=(const ArenaAllocator<T, ArenaT>& lhs, const ArenaAllocator<U, ArenaT>& rhs)noexcept{ return !(lhs == rhs); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename ArenaT, ArenaT& (*DefaultArena)()>
class DefaultArenaAllocator : public ArenaAllocator<T, ArenaT>{
    template<typename U, typename A, A& (*Provider)()>
    friend class DefaultArenaAllocator;


public:
    using Base = ArenaAllocator<T, ArenaT>;
    using value_type = typename Base::value_type;
    using size_type = typename Base::size_type;
    using pointer = typename Base::pointer;


public:
    template<typename U>
    struct rebind{
        using other = DefaultArenaAllocator<U, ArenaT, DefaultArena>;
    };


public:
    DefaultArenaAllocator()noexcept(noexcept(Base(DefaultArena())))
        : Base(DefaultArena())
    {}
    constexpr DefaultArenaAllocator(ArenaT& arena)noexcept
        : Base(arena)
    {}
    constexpr DefaultArenaAllocator(const DefaultArenaAllocator&)noexcept = default;
    constexpr ~DefaultArenaAllocator()noexcept = default;


public:
    constexpr DefaultArenaAllocator& operator=(const DefaultArenaAllocator&)noexcept = default;


public:
    template<typename U>
    constexpr DefaultArenaAllocator(const DefaultArenaAllocator<U, ArenaT, DefaultArena>& other)noexcept
        : Base(static_cast<const ArenaAllocator<U, ArenaT>&>(other))
    {}
};

template<typename T, typename U, typename ArenaT, ArenaT& (*DefaultArena)()>
inline b8 operator==(const DefaultArenaAllocator<T, ArenaT, DefaultArena>& lhs, const DefaultArenaAllocator<U, ArenaT, DefaultArena>& rhs)noexcept{
    return lhs.arenaPtr() == rhs.arenaPtr();
}

template<typename T, typename U, typename ArenaT, ArenaT& (*DefaultArena)()>
inline b8 operator!=(const DefaultArenaAllocator<T, ArenaT, DefaultArena>& lhs, const DefaultArenaAllocator<U, ArenaT, DefaultArena>& rhs)noexcept{ return !(lhs == rhs); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename ArenaT>
class ArenaCacheAlignedAllocator : public AdaptorDetail::ArenaAllocatorBase<T, ArenaT, ArenaCacheAlignedAllocator<T, ArenaT>>{
    template<typename U, typename A>
    friend class ArenaCacheAlignedAllocator;


public:
    using Base = AdaptorDetail::ArenaAllocatorBase<T, ArenaT, ArenaCacheAlignedAllocator<T, ArenaT>>;
    using value_type = typename Base::value_type;
    using size_type = typename Base::size_type;
    using pointer = typename Base::pointer;


public:
    template<typename U>
    struct rebind{
        using other = ArenaCacheAlignedAllocator<U, ArenaT>;
    };


public:
    using Base::Base;


public:
    [[nodiscard]] static size_type Alignment()noexcept{
        return AdaptorDetail::CacheLineAllocationAlignment(static_cast<size_type>(alignof(value_type)));
    }


public:
    constexpr ArenaCacheAlignedAllocator()noexcept = default;
    constexpr ArenaCacheAlignedAllocator(const ArenaCacheAlignedAllocator&)noexcept = default;
    constexpr ~ArenaCacheAlignedAllocator()noexcept = default;


public:
    constexpr ArenaCacheAlignedAllocator& operator=(const ArenaCacheAlignedAllocator&)noexcept = default;


public:
    template<typename U>
    constexpr ArenaCacheAlignedAllocator(const ArenaCacheAlignedAllocator<U, ArenaT>& other)noexcept
        : Base(other.arenaPtr())
    {}


public:
    [[nodiscard]] size_type max_size()const noexcept{
        return (Limit<size_type>::s_Max - Alignment()) / sizeof(value_type);
    }
};

template<typename T, typename U, typename ArenaT>
inline b8 operator==(const ArenaCacheAlignedAllocator<T, ArenaT>& lhs, const ArenaCacheAlignedAllocator<U, ArenaT>& rhs)noexcept{
    return lhs.arenaPtr() == rhs.arenaPtr();
}

template<typename T, typename U, typename ArenaT>
inline b8 operator!=(const ArenaCacheAlignedAllocator<T, ArenaT>& lhs, const ArenaCacheAlignedAllocator<U, ArenaT>& rhs)noexcept{ return !(lhs == rhs); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

