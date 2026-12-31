// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_borrow.h"

#include <cstdlib>
#include <cstring>
#include <new>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<class... T>
using Void_T = void;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<b8 Val>
using BoolConstant = IntegralConstant<b8, Val>;

using TrueType = BoolConstant<true>;
using FalseType = BoolConstant<false>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace TypePropertiesDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct IsReferenceWrapper : public FalseType{};
template<typename T>
struct IsReferenceWrapper<ReferenceWrapper<T>> : public TrueType{};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename = void>
struct IsCompleteType : public FalseType{};
template<typename T>
struct IsCompleteType<T, Void_T<decltype(sizeof(T) != 0)>> : public TrueType{};
template<>
struct IsCompleteType<const volatile void> : public FalseType{};
template<>
struct IsCompleteType<const void> : public FalseType{};
template<>
struct IsCompleteType<volatile void> : public FalseType{};
template<>
struct IsCompleteType<void> : public FalseType{};
template<typename T>
struct IsCompleteType<T, EnableIf_T<IsFunction_V<T>>> : public TrueType{};

template<typename T>
inline constexpr b8 IsCompleteType_V = IsCompleteType<T, void>::value;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct IsReferenceWrapper : public TypePropertiesDetail::IsReferenceWrapper<typename RemoveCV<T>::type>{};

template<typename T>
struct RemoveReferenceWrapper{ typedef T type; };
template<typename T>
struct RemoveReferenceWrapper<ReferenceWrapper<T>>{ typedef T& type; };
template<typename T>
struct RemoveReferenceWrapper<const ReferenceWrapper<T>>{ typedef T& type; };
template<typename T>
using RemoveReferenceWrapper_T = typename RemoveReferenceWrapper<T>::type;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CONTAINER>
constexpr BackInsertIterator<CONTAINER> BackInserter(CONTAINER& container)noexcept{ return BackInsertIterator<CONTAINER>(container); }

template<typename CONTAINER>
constexpr auto LengthOf(const CONTAINER& container)noexcept(noexcept(container.size()))->decltype(container.size()){ return container.size(); }

template<typename T, size_t Size>
constexpr auto LengthOf(const T(&)[Size])noexcept{ return Size; }

template<typename T>
constexpr T&& Forward(RemoveReference_T<T>& v)noexcept{ return static_cast<T&&>(v); }

template<typename T>
constexpr T&& Forward(RemoveReference_T<T>&& v)noexcept{
    static_assert(!IsLValueReference_V<T>, "bad forward call");
    return static_cast<T&&>(v);
}

template<typename T>
constexpr RemoveReference_T<T>&& Move(T&& v)noexcept{ return static_cast<RemoveReference_T<T>&&>(v); }

template<typename T>
[[nodiscard]] constexpr T* Launder(T* location)noexcept{ return std::launder(location); }

#if defined(__cpp_lib_start_lifetime_as) && (__cpp_lib_start_lifetime_as >= 202207L)
inline constexpr b8 s_HasConstStartLifetimeAsArray = true;

template<typename T>
[[nodiscard]] T* StartLifetimeAsArray(void* const location, const usize count)noexcept{
    static_assert(IsCompleteType_V<T> && IsImplicitLifetime_V<T> && IsSame_V<T, RemoveCV_T<T>>);
    if(count == 0u || !location)
        return static_cast<T*>(location);
    if(count > (~static_cast<usize>(0u)) / sizeof(T) || reinterpret_cast<usize>(location) % alignof(T) != 0u)
        std::abort();
    return std::start_lifetime_as_array<T>(location, count);
}

template<typename T>
[[nodiscard]] const T* StartLifetimeAsArray(const void* const location, const usize count)noexcept{
    static_assert(IsCompleteType_V<T> && IsImplicitLifetime_V<T> && IsSame_V<T, RemoveCV_T<T>>);
    if(count == 0u || !location)
        return static_cast<const T*>(location);
    if(count > (~static_cast<usize>(0u)) / sizeof(T) || reinterpret_cast<usize>(location) % alignof(T) != 0u)
        std::abort();
    return std::start_lifetime_as_array<T>(location, count);
}
#else
inline constexpr b8 s_HasConstStartLifetimeAsArray = false;

template<typename T>
[[nodiscard]] T* StartLifetimeAsArray(void* const location, const usize count)noexcept{
    static_assert(IsCompleteType_V<T> && IsImplicitLifetime_V<T> && IsSame_V<T, RemoveCV_T<T>>);
    if(count == 0u || !location)
        return static_cast<T*>(location);
    if(count > (~static_cast<usize>(0u)) / sizeof(T) || reinterpret_cast<usize>(location) % alignof(T) != 0u)
        std::abort();
    std::memmove(location, location, count * sizeof(T));
    return Launder(static_cast<T*>(location));
}
#endif

template<typename T, typename... Args>
constexpr T* ConstructAt(T* location, Args&&... args)noexcept(noexcept(std::construct_at(location, Forward<Args>(args)...))){
    return std::construct_at(location, Forward<Args>(args)...);
}

template<typename T>
constexpr void DestroyAt(T* location)noexcept(noexcept(std::destroy_at(location))){
    std::destroy_at(location);
}

template<typename T>
[[nodiscard]] constexpr T* AddressOf(T& value)noexcept{ return std::addressof(value); }
template<typename T>
const T* AddressOf(const T&&) = delete;

template<typename T>
[[nodiscard]] usize ObjectAddressKey(const T& value)noexcept{ return reinterpret_cast<usize>(AddressOf(value)); }

template<typename T>
[[nodiscard]] constexpr b8 SameAddress(const T& lhs, const T& rhs)noexcept{ return AddressOf(lhs) == AddressOf(rhs); }

template<typename T>
[[nodiscard]] auto DeclVal()noexcept->decltype(std::declval<T>());

template<typename T>
constexpr void Swap(T& lhs, T& rhs)noexcept(noexcept(std::swap(lhs, rhs))){ std::swap(lhs, rhs); }

template<typename T, typename U = T>
constexpr T Exchange(T& object, U&& value)noexcept(noexcept(std::exchange(object, Forward<U>(value)))){
    return std::exchange(object, Forward<U>(value));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

