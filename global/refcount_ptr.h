// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "assert.h"
#include "atomic.h"
#include "compressed_pair.h"
#include "smart_ptr.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
concept RefCountOperations = requires(T& obj){
    { obj.addReference() }->SameAs<u32>;
    { obj.release() }->SameAs<u32>;
};

template<typename T>
concept RefCountClass = IsClass_V<T>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace RefCountPtrDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
u32 RefCountAddReference(T* p)noexcept{
    static_assert(RefCountOperations<T>, "RefCountPtr target must provide addReference() and release().");
    return p->addReference();
}

template<typename T>
u32 RefCountRelease(T* p)noexcept{
    static_assert(RefCountOperations<T>, "RefCountPtr target must provide addReference() and release().");
    return p->release();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AdoptRefT{ explicit AdoptRefT()noexcept = default; };
inline constexpr AdoptRefT s_AdoptRef{};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<RefCountClass T, typename Deleter = DefaultDeleter<T>>
class RefCountPtr{
    static_assert(!IsRValueReference<Deleter>::value, "The supplied Deleter cannot be a r-value reference.");


public:
    using deleter_type = Deleter;
    using element_type = T;
    using this_type = RefCountPtr<element_type, deleter_type>;
    using pointer = typename SmartPtrDetail::UniquePointerType<element_type, deleter_type>::type;


private:
    template<typename U>
    using EnableUFromRawPtr = typename EnableIf<!IsArray<U>::value && IsConvertible<U*, pointer>::value>::type;


protected:
    static void InternalAddRef(pointer p)noexcept{
        if(p){
            using RefCountPtrDetail::RefCountAddReference;
            RefCountAddReference(p);
        }
    }


public:
    constexpr RefCountPtr()noexcept
        : m_pair(pointer())
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
    }
    constexpr RefCountPtr(Nullptr)noexcept
        : m_pair(pointer())
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
    }
    RefCountPtr(pointer value)noexcept
        : m_pair(value)
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
        InternalAddRef(value);
    }
    constexpr RefCountPtr(pointer value, AdoptRefT)noexcept
        : m_pair(value)
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
    }
    RefCountPtr(pointer value, typename Conditional<IsLValueReference<deleter_type>::value, deleter_type, typename AddLValueReference<const deleter_type>::type>::type deleter)noexcept
        : m_pair(value, deleter)
    {
        InternalAddRef(value);
    }
    constexpr RefCountPtr(pointer value, typename Conditional<IsLValueReference<deleter_type>::value, deleter_type, typename AddLValueReference<const deleter_type>::type>::type deleter, AdoptRefT)noexcept
        : m_pair(value, deleter)
    {}
    RefCountPtr(pointer value, typename RemoveReference<deleter_type>::type&& deleter)noexcept
        : m_pair(value, Move(deleter))
    {
        static_assert(!IsLValueReference<deleter_type>::value, "deleter_type reference refers to an rvalue deleter. The reference will probably become invalid before used. Change the deleter_type to not be a reference or construct with permanent deleter.");
        InternalAddRef(value);
    }
    constexpr RefCountPtr(pointer value, typename RemoveReference<deleter_type>::type&& deleter, AdoptRefT)noexcept
        : m_pair(value, Move(deleter))
    {
        static_assert(!IsLValueReference<deleter_type>::value, "deleter_type reference refers to an rvalue deleter. The reference will probably become invalid before used. Change the deleter_type to not be a reference or construct with permanent deleter.");
    }
    constexpr RefCountPtr(this_type&& x)noexcept
        : m_pair(x.release(), Forward<deleter_type>(x.getDeleter()))
    {}
    RefCountPtr(const RefCountPtr& rhs)noexcept
        : m_pair(rhs.m_pair.first(), rhs.m_pair.second())
    {
        InternalAddRef(m_pair.first());
    }
    ~RefCountPtr()noexcept{ reset(); }


public:
    this_type& operator=(this_type&& x)noexcept{
        if(this != &x){
            reset();
            m_pair.first() = x.release();
            m_pair.second() = Move(Forward<deleter_type>(x.getDeleter()));
        }
        return *this;
    }

    template<typename U, typename E>
    typename EnableIf<!IsArray<U>::value && IsConvertible<typename RefCountPtr<U, E>::pointer, pointer>::value && IsAssignable<deleter_type&, E&&>::value, this_type&>::type operator=(RefCountPtr<U, E>&& u)noexcept{
        reset();
        m_pair.first() = u.release();
        m_pair.second() = Move(Forward<E>(u.getDeleter()));
        return *this;
    }

    this_type& operator=(const this_type& x)noexcept{
        if(this != &x){
            pointer newp = x.get();
            InternalAddRef(newp);

            pointer oldp = Exchange(m_pair.first(), newp);
            internalRelease(oldp);

            m_pair.second() = x.getDeleter();
        }
        return *this;
    }

    template<typename U, typename E>
    typename EnableIf<!IsArray<U>::value && IsConvertible<typename RefCountPtr<U, E>::pointer, pointer>::value && IsAssignable<deleter_type&, const E&>::value, this_type&>::type operator=(const RefCountPtr<U, E>& u)noexcept{
        pointer newp = u.get();
        InternalAddRef(newp);

        pointer oldp = Exchange(m_pair.first(), newp);
        internalRelease(oldp);

        m_pair.second() = u.getDeleter();
        return *this;
    }

    this_type& operator=(T* newp)noexcept(noexcept(reset(newp))){
        reset(newp);
        return *this;
    }

    template<typename U>
    typename EnableIf<!IsArray<U>::value && IsConvertible<U*, pointer>::value, this_type&>::type operator=(U* newp)noexcept(noexcept(reset(newp))){
        reset(newp);
        return *this;
    }

    this_type& operator=(Nullptr)noexcept{
        reset();
        return *this;
    }

    typename AddLValueReference<T>::type operator*()const noexcept(IsPointer_V<pointer>){ return *m_pair.first(); }

    pointer operator->()const noexcept(noexcept(DeclVal<void(*)(pointer)noexcept>()(m_pair.first()))){ return m_pair.first(); }

    explicit operator b8()const noexcept(noexcept(DeclVal<void(*)(b8)noexcept>()((m_pair.first() != pointer())))){ return (m_pair.first() != pointer()); }


public:
    template<typename U, typename = EnableUFromRawPtr<U>>
    explicit RefCountPtr(U* p)noexcept
        : m_pair(pointer(p))
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
        InternalAddRef(m_pair.first());
    }
    template<typename U, typename = EnableUFromRawPtr<U>>
    constexpr RefCountPtr(U* p, AdoptRefT)noexcept
        : m_pair(pointer(p))
    {
        static_assert(!IsPointer<deleter_type>::value, "RefCountPtr deleter default-constructed with null pointer. Use a different constructor or change your deleter to a class.");
    }
    template<typename U, typename = EnableUFromRawPtr<U>>
    RefCountPtr(U* value, typename Conditional<IsLValueReference<deleter_type>::value, deleter_type, typename AddLValueReference<const deleter_type>::type>::type deleter)noexcept
        : m_pair(value, deleter)
    {
        InternalAddRef(value);
    }
    template<typename U, typename = EnableUFromRawPtr<U>>
    constexpr RefCountPtr(U* value, typename Conditional<IsLValueReference<deleter_type>::value, deleter_type, typename AddLValueReference<const deleter_type>::type>::type deleter, AdoptRefT)noexcept
        : m_pair(value, deleter)
    {}
    template<typename U, typename = EnableUFromRawPtr<U>>
    RefCountPtr(U* value, typename RemoveReference<deleter_type>::type&& deleter)noexcept
        : m_pair(value, Move(deleter))
    {
        static_assert(!IsLValueReference<deleter_type>::value, "deleter_type reference refers to an rvalue deleter. The reference will probably become invalid before used. Change the deleter_type to not be a reference or construct with permanent deleter.");
        InternalAddRef(value);
    }
    template<typename U, typename = EnableUFromRawPtr<U>>
    constexpr RefCountPtr(U* value, typename RemoveReference<deleter_type>::type&& deleter, AdoptRefT)noexcept
        : m_pair(value, Move(deleter))
    {
        static_assert(!IsLValueReference<deleter_type>::value, "deleter_type reference refers to an rvalue deleter. The reference will probably become invalid before used. Change the deleter_type to not be a reference or construct with permanent deleter.");
    }
    template<typename U, typename E>
    constexpr RefCountPtr(
        RefCountPtr<U, E>&& u,
        typename EnableIf<!IsArray<U>::value && IsConvertible<typename RefCountPtr<U, E>::pointer, pointer>::value && IsConvertible<E, deleter_type>::value && (IsSame<deleter_type, E>::value || !IsLValueReference<deleter_type>::value)>::type* = 0
    )noexcept
        : m_pair(u.release(), Forward<E>(u.getDeleter()))
    {}

    template<typename U, typename E>
    RefCountPtr(
        const RefCountPtr<U, E>& u,
        typename EnableIf<!IsArray<U>::value && IsConvertible<typename RefCountPtr<U, E>::pointer, pointer>::value && IsConvertible<E, deleter_type>::value && (IsSame<deleter_type, E>::value || !IsLValueReference<deleter_type>::value)>::type* = 0
    )noexcept
        : m_pair(u.get(), u.getDeleter())
    {
        InternalAddRef(m_pair.first());
    }


public:
    u32 reset(pointer value = pointer())noexcept{
        u32 ref = 0;
        if(value != m_pair.first()){
            InternalAddRef(value);

            pointer oldp = Exchange(m_pair.first(), value);
            ref = internalRelease(oldp);
        }
        return ref;
    }

    pointer release()noexcept{
        return Exchange(m_pair.first(), pointer());
    }

    void swap(this_type& x)noexcept{ m_pair.swap(x.m_pair); }

    pointer get()const noexcept(noexcept(DeclVal<void(*)(pointer)noexcept>()(m_pair.first()))){ return m_pair.first(); }

    [[nodiscard]] usize identity()const noexcept(noexcept(this->get())){
        return reinterpret_cast<usize>(this->get());
    }

    [[nodiscard]] b8 valid()const noexcept(noexcept(DeclVal<void(*)(b8)noexcept>()((m_pair.first() != pointer())))){ return (m_pair.first() != pointer()); }

    [[nodiscard]] typename AddLValueReference<T>::type deref()const noexcept(IsPointer_V<pointer>){
        FOUNDATION_ASSERT_MSG(m_pair.first() != pointer(), "RefCountPtr requires non-null pointer");
        return *m_pair.first();
    }

    deleter_type& getDeleter()noexcept{ return m_pair.second(); }

    const deleter_type& getDeleter()const noexcept{ return m_pair.second(); }


protected:
    u32 internalRelease(pointer& target)noexcept{
        u32 newCount = 0;
        if(target){
            pointer p = target;
            target = nullptr;

            using RefCountPtrDetail::RefCountRelease;
            newCount = RefCountRelease(p);
            if(!newCount)
                getDeleter()(p);
        }
        return newCount;
    }


protected:
    CompressedPair<pointer, deleter_type> m_pair;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
class RefCounter : public T{
public:
    template<typename... Args>
    explicit RefCounter(Args&&... args)noexcept(IsNothrowConstructible_V<T, Args&&...>)
        : T(Forward<Args>(args)...)
    {}


public:
    u32 addReference()noexcept{ return m_referenceCount.fetch_add(1, MemoryOrder::relaxed) + 1; }

    [[nodiscard]] b8 tryAddReference()noexcept{
        u32 current = m_referenceCount.load(MemoryOrder::relaxed);
        while(current != 0u){
            if(m_referenceCount.compare_exchange_weak(current, current + 1u, MemoryOrder::acquire, MemoryOrder::relaxed))
                return true;
        }
        return false;
    }

    u32 release()noexcept{
        u32 old = m_referenceCount.fetch_sub(1, MemoryOrder::release);
        if(old == 1){
            AtomicThreadFence(MemoryOrder::acquire);
            return 0;
        }
        return old - 1;
    }

    u32 getReferenceCount()const noexcept{ return m_referenceCount.load(MemoryOrder::relaxed); }


private:
    Atomic<u32> m_referenceCount{1};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename... Args>
inline typename EnableIf<!IsArray<T>::value, RefCountPtr<T>>::type MakeRefCount(Args&&... args)noexcept(noexcept(RefCountPtr<T>(new T(Forward<Args>(args)...), s_AdoptRef))){
    return RefCountPtr<T>(new T(Forward<Args>(args)...), s_AdoptRef);
}
template<typename T, typename... Args>
typename EnableIf<IsBoundedArray<T>::value>::type MakeRefCount(Args&&...) = delete;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace std{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename D>
struct hash<RefCountPtr<T, D>>{
    size_t operator()(const RefCountPtr<T, D>& x)const noexcept(noexcept(DeclVal<void(*)(size_t)noexcept>()(std::hash<typename RefCountPtr<T, D>::pointer>()(x.get())))){ return std::hash<typename RefCountPtr<T, D>::pointer>()(x.get()); }
};

template<typename T, typename D>
inline void swap(RefCountPtr<T, D>& a, RefCountPtr<T, D>& b)noexcept{ a.swap(b); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_SMART_PTR_COMPARISON_OPERATORS(RefCountPtr)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

