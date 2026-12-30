// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "assert.h"
#include "compressed_pair.h"
#include "expected.h"
#include "smart_ptr.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace UniquePtrDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename Deleter>
struct OwnerTransferTag{};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename Deleter>
class Storage{
public:
    using deleter_type = Deleter;
    using element_type = T;
    using pointer = typename SmartPtrDetail::UniquePointerType<element_type, deleter_type>::type;
    using deleter_param_type = typename Conditional<IsLValueReference<deleter_type>::value, deleter_type, typename AddLValueReference<const deleter_type>::type>::type;
    using deleter_rvalue_param_type = typename RemoveReference<deleter_type>::type&&;


protected:
    static void AssertDefaultConstructedDeleterValid()noexcept{
        static_assert(!IsPointer<deleter_type>::value, "UniquePtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
    }

    static void AssertRValueDeleterValid()noexcept{
        static_assert(!IsLValueReference<deleter_type>::value, "deleter_type reference refers to an rvalue deleter. The reference will probably become invalid before used. Change the deleter_type to not be a reference or construct with permanent deleter.");
    }


protected:
    constexpr Storage()noexcept
        : m_pair(pointer())
    {}
    explicit Storage(pointer value)noexcept
        : m_pair(value)
    {}


protected:
    template<typename DeleterArg>
    Storage(pointer value, DeleterArg&& deleter)noexcept
        : m_pair(value, Forward<DeleterArg>(deleter))
    {}
    template<typename OtherDeleter, typename Owner>
    Storage(Owner& owner, OwnerTransferTag<OtherDeleter>)noexcept
        : m_pair(pointer(), deleter_type(owner.getDeleter(), owner.get()))
    {
        m_pair.first() = owner.release();
    }


public:
    void reset(pointer value = pointer())noexcept{
        if(value != m_pair.first()){
            pointer previousValue = Exchange(m_pair.first(), value);
            if(previousValue)
                getDeleter()(previousValue);
        }
    }

    pointer release()noexcept{
        pointer const temp = m_pair.first();
        m_pair.first() = pointer();
        return temp;
    }

    pointer get()const noexcept(noexcept(DeclVal<void(*)(pointer)noexcept>()(m_pair.first()))){ return m_pair.first(); }

    deleter_type& getDeleter()noexcept{ return m_pair.second(); }

    const deleter_type& getDeleter()const noexcept{ return m_pair.second(); }


protected:
    void swapStorage(Storage& x)noexcept{ m_pair.swap(x.m_pair); }

    template<typename OtherDeleter, typename Owner>
    void moveAssignFrom(Owner& owner)noexcept{
        if constexpr(SmartPtrDetail::IsArenaDeleterConversion_V<OtherDeleter, deleter_type>){
            RemoveReference_T<deleter_type> converted(owner.getDeleter(), owner.get());
            reset(owner.release());
            getDeleter() = Move(converted);
        }
        else{
            reset(owner.release());
            getDeleter() = Move(Forward<OtherDeleter>(owner.getDeleter()));
        }
    }


private:
    CompressedPair<pointer, deleter_type> m_pair;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#define FOUNDATION_UNIQUE_PTR_NULL_CONSTRUCTORS \
    constexpr UniquePtr()noexcept \
        : base_type(pointer()) \
    { \
        base_type::AssertDefaultConstructedDeleterValid(); \
    } \
    constexpr UniquePtr(Nullptr)noexcept \
        : base_type(pointer()) \
    { \
        base_type::AssertDefaultConstructedDeleterValid(); \
    }

template<typename T, typename Deleter = DefaultDeleter<T>>
class UniquePtr : private UniquePtrDetail::Storage<T, Deleter>{
    static_assert(!IsRValueReference<Deleter>::value, "The supplied Deleter cannot be a r-value reference.");


public:
    using deleter_type = Deleter;
    using element_type = T;
    using this_type = UniquePtr<element_type, deleter_type>;
    using pointer = typename SmartPtrDetail::UniquePointerType<element_type, deleter_type>::type;
    using base_type = UniquePtrDetail::Storage<element_type, deleter_type>;
    using deleter_param_type = typename base_type::deleter_param_type;
    using deleter_rvalue_param_type = typename base_type::deleter_rvalue_param_type;


public:
    FOUNDATION_UNIQUE_PTR_NULL_CONSTRUCTORS
    explicit UniquePtr(pointer value)noexcept
        : base_type(value)
    {
        base_type::AssertDefaultConstructedDeleterValid();
    }
    UniquePtr(pointer value, deleter_param_type deleter)noexcept
        : base_type(value, deleter)
    {}
    UniquePtr(pointer value, deleter_rvalue_param_type deleter)noexcept
        : base_type(value, Move(deleter))
    {
        base_type::AssertRValueDeleterValid();
    }
    template<typename U, typename E>
    requires(SmartPtrDetail::IsArenaDeleterConversion_V<E, deleter_type> && IsConvertible_V<U*, pointer> && IsConstructible_V<deleter_type, E&, U*>)
    UniquePtr(U* value, E&& deleter)noexcept
        : base_type(static_cast<pointer>(value), deleter_type(deleter, value))
    {}
    template<typename E>
    requires(SmartPtrDetail::IsArenaDeleterConversion_V<E, deleter_type> && IsConstructible_V<deleter_type, E&, Nullptr>)
    UniquePtr(Nullptr, E&& deleter)noexcept
        : base_type(pointer(), deleter_type(deleter, nullptr))
    {}
    UniquePtr(this_type&& x)noexcept
        : base_type(x.release(), Forward<deleter_type>(x.getDeleter()))
    {}
    template<typename U, typename E>
    UniquePtr(
        UniquePtr<U, E>&& u,
        typename EnableIf<!IsArray<U>::value&& IsConvertible<typename UniquePtr<U, E>::pointer, pointer>::value&& IsConvertible<E, deleter_type>::value && (IsSame<deleter_type, E>::value || !IsLValueReference<deleter_type>::value)>::type* = 0
    )noexcept
        : base_type(u.release(), Forward<E>(u.getDeleter()))
    {}
    template<typename U, typename E>
    requires(!IsArray_V<U> && !IsReference_V<deleter_type> && IsConvertible_V<typename UniquePtr<U, E>::pointer, pointer> && SmartPtrDetail::IsArenaDeleterConversion_V<E, deleter_type> && IsConstructible_V<deleter_type, E&, typename UniquePtr<U, E>::pointer>)
    UniquePtr(UniquePtr<U, E>&& u)noexcept
        : base_type(u, UniquePtrDetail::OwnerTransferTag<E>{})
    {}
    UniquePtr(const this_type&) = delete;
    ~UniquePtr()noexcept{ reset(); }


public:
    UniquePtr& operator=(const this_type&) = delete;

    UniquePtr& operator=(pointer value) = delete;

    this_type& operator=(this_type&& x)noexcept{
        base_type::template moveAssignFrom<deleter_type>(x);
        return *this;
    }

    template<typename U, typename E>
    typename EnableIf<
        !IsArray<U>::value && IsConvertible<typename UniquePtr<U, E>::pointer, pointer>::value
        && (
            IsAssignable<deleter_type&, E&&>::value
            || (
                SmartPtrDetail::IsArenaDeleterConversion_V<E, deleter_type>
                && IsConstructible_V<RemoveReference_T<deleter_type>, E&, typename UniquePtr<U, E>::pointer>
                && IsAssignable_V<deleter_type&, RemoveReference_T<deleter_type>&&>
            )
        )
        , this_type&
    >::type operator=(UniquePtr<U, E>&& u)noexcept{
        base_type::template moveAssignFrom<E>(u);
        return *this;
    }

    this_type& operator=(Nullptr)noexcept{
        reset();
        return *this;
    }

    typename AddLValueReference<T>::type operator*()const noexcept(IsPointer_V<pointer>){ return *get(); }

    pointer operator->()const noexcept(noexcept(get())){ return get(); }

    explicit operator b8()const noexcept(noexcept(DeclVal<void(*)(b8)noexcept>()((get() != pointer())))){ return (get() != pointer()); }


public:
    using base_type::reset;
    using base_type::release;
    using base_type::get;
    using base_type::getDeleter;


public:
    [[nodiscard]] b8 valid()const noexcept(noexcept(DeclVal<void(*)(b8)noexcept>()((get() != pointer())))){ return (get() != pointer()); }

    [[nodiscard]] typename AddLValueReference<T>::type deref()const noexcept(IsPointer_V<pointer>){
        FOUNDATION_ASSERT_MSG(get() != pointer(), "UniquePtr requires non-null pointer");
        return *get();
    }

    void swap(this_type& x)noexcept{ base_type::swapStorage(x); }
};
template<typename T, typename Deleter>
class UniquePtr<T[], Deleter> : private UniquePtrDetail::Storage<T, Deleter>{
public:
    using deleter_type = Deleter;
    using element_type = T;
    using this_type = UniquePtr<element_type[], deleter_type>;
    using pointer = typename SmartPtrDetail::UniquePointerType<element_type, deleter_type>::type;
    using base_type = UniquePtrDetail::Storage<element_type, deleter_type>;
    using deleter_param_type = typename base_type::deleter_param_type;
    using deleter_rvalue_param_type = typename base_type::deleter_rvalue_param_type;


public:
    FOUNDATION_UNIQUE_PTR_NULL_CONSTRUCTORS
    template<typename P, typename = EnableIf_T<SmartPtrDetail::IsArrayCvConvertible<P, pointer>::value>>
    explicit UniquePtr(P array)noexcept
        : base_type(array)
    {
        base_type::AssertDefaultConstructedDeleterValid();
    }
    template<typename P>
    UniquePtr(P array, deleter_param_type deleter, typename EnableIf<SmartPtrDetail::IsArrayCvConvertible<P, pointer>::value>::type* = 0)noexcept
        : base_type(array, deleter)
    {}
    template<typename P>
    UniquePtr(P array, deleter_rvalue_param_type deleter, EnableIf_T<SmartPtrDetail::IsArrayCvConvertible<P, pointer>::value>* = 0)noexcept
        : base_type(array, Move(deleter))
    {
        base_type::AssertRValueDeleterValid();
    }
    UniquePtr(this_type&& x)noexcept
        : base_type(x.release(), Forward<deleter_type>(x.getDeleter()))
    {}
    template<typename U, typename E>
    UniquePtr(
        UniquePtr<U, E>&& u,
        typename EnableIf<SmartPtrDetail::IsSafeArrayConversion<T, pointer, U, typename UniquePtr<U, E>::pointer>::value && IsConvertible<E, deleter_type>::value && (!IsLValueReference<deleter_type>::value || IsSame<E, deleter_type>::value)>::type* = 0
    )noexcept
        : base_type(u.release(), Forward<E>(u.getDeleter()))
    {}
    UniquePtr(const this_type&) = delete;
    ~UniquePtr()noexcept{ reset(); }


public:
    UniquePtr& operator=(const this_type&) = delete;

    UniquePtr& operator=(pointer array) = delete;

    this_type& operator=(this_type&& x)noexcept{
        base_type::template moveAssignFrom<deleter_type>(x);
        return *this;
    }

    template<typename U, typename E>
    typename EnableIf<SmartPtrDetail::IsSafeArrayConversion<T, pointer, U, typename UniquePtr<U, E>::pointer>::value&& IsAssignable<deleter_type&, E&&>::value, this_type&>::type operator=(UniquePtr<U, E>&& u)noexcept{
        base_type::template moveAssignFrom<E>(u);
        return *this;
    }

    this_type& operator=(Nullptr)noexcept{
        reset();
        return *this;
    }

    explicit operator b8()const noexcept(noexcept(DeclVal<void(*)(b8)noexcept>()((get() != pointer())))){ return (get() != pointer()); }

    typename AddLValueReference<T>::type operator[](ptrdiff_t i)const noexcept(IsPointer_V<pointer>){ return get()[i]; }


public:
    using base_type::reset;
    using base_type::release;
    using base_type::get;
    using base_type::getDeleter;


public:
    [[nodiscard]] b8 valid()const noexcept(noexcept(this->m_owner.valid())){ return this->m_owner.valid(); }

    void swap(this_type& x)noexcept{ base_type::swapStorage(x); }
};

#undef FOUNDATION_UNIQUE_PTR_NULL_CONSTRUCTORS


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename Deleter = DefaultDeleter<T>>
class NotNullUniquePtr{
private:
    static_assert(!IsArray<T>::value, "NotNullUniquePtr does not support array types.");


public:
    using element_type = T;
    using deleter_type = Deleter;
    using owner_type = UniquePtr<element_type, deleter_type>;
    using pointer = typename owner_type::pointer;


public:
    NotNullUniquePtr() = delete;
    NotNullUniquePtr(Nullptr) = delete;
    explicit NotNullUniquePtr(owner_type&& owner)noexcept
        : m_owner(Move(owner))
    {
        FOUNDATION_ASSERT_MSG(m_owner.get(), "NotNullUniquePtr requires non-null owner");
    }
    NotNullUniquePtr(NotNullUniquePtr&&)noexcept = default;
    NotNullUniquePtr(const NotNullUniquePtr&) = delete;


public:
    NotNullUniquePtr& operator=(NotNullUniquePtr&&)noexcept = default;

    NotNullUniquePtr& operator=(const NotNullUniquePtr&) = delete;

    NotNullUniquePtr& operator=(Nullptr) = delete;

    typename AddLValueReference<element_type>::type operator*()const noexcept(noexcept(*m_owner)){
        return *m_owner;
    }

    pointer operator->()const noexcept(noexcept(m_owner.get())){ return m_owner.get(); }


public:
    [[nodiscard]] pointer get()const noexcept(noexcept(m_owner.get())){ return m_owner.get(); }

    [[nodiscard]] b8 valid()const noexcept(noexcept(this->m_owner.valid())){ return this->m_owner.valid(); }

    [[nodiscard]] typename AddLValueReference<element_type>::type deref()const noexcept(noexcept(*m_owner)){ return *m_owner; }

    [[nodiscard]] owner_type& owner()noexcept{ return m_owner; }

    [[nodiscard]] const owner_type& owner()const noexcept{ return m_owner; }


private:
    owner_type m_owner;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename... Args>
inline typename EnableIf<!IsArray<T>::value, UniquePtr<T>>::type MakeUnique(Args&&... args)noexcept(noexcept(UniquePtr<T>(new T(Forward<Args>(args)...)))){
    return UniquePtr<T>(new T(Forward<Args>(args)...));
}

template<typename T>
inline typename EnableIf<IsUnboundedArray<T>::value, UniquePtr<T>>::type MakeUnique(usize n)noexcept(noexcept(UniquePtr<T>(new typename RemoveExtent<T>::type[n]))){
    using TBase = typename RemoveExtent<T>::type;
    return UniquePtr<T>(new TBase[n]);
}
template<typename T, typename... Args>
typename EnableIf<IsBoundedArray<T>::value>::type MakeUnique(Args&&...) = delete;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename Deleter>
[[nodiscard]] inline NotNullUniquePtr<T, Deleter> MakeNotNullUnique(UniquePtr<T, Deleter>&& owner)noexcept{
    return NotNullUniquePtr<T, Deleter>(Move(owner));
}

template<typename T, typename Deleter>
[[nodiscard]] inline UniquePtr<T, Deleter> TakeUnique(UniquePtr<T, Deleter>& owner)noexcept{
    return Move(owner);
}

template<typename T, typename Deleter>
[[nodiscard]] inline NotNullUniquePtr<T, Deleter> TakeNotNullUnique(NotNullUniquePtr<T, Deleter>& owner)noexcept{
    return Move(owner);
}

template<typename T, typename Deleter>
[[nodiscard]] inline Expected<NotNullUniquePtr<T, Deleter>> TryTakeNotNullUnique(UniquePtr<T, Deleter>& owner)noexcept{
    if(!owner)
        return MakeUnexpected(Failure{});
    return MakeNotNullUnique(Move(owner));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace std{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename D>
struct hash<UniquePtr<T, D>>{
    size_t operator()(const UniquePtr<T, D>& x)const noexcept(noexcept(DeclVal<void(*)(size_t)noexcept>()(std::hash<typename UniquePtr<T, D>::pointer>()(x.get())))){ return std::hash<typename UniquePtr<T, D>::pointer>()(x.get()); }
};

template<typename T, typename D>
inline void swap(UniquePtr<T, D>& a, UniquePtr<T, D>& b)noexcept{ a.swap(b); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_SMART_PTR_COMPARISON_OPERATORS(UniquePtr)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

