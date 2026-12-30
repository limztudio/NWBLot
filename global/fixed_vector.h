// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "array.h"
#include "generic.h"
#include "not_null.h"
#include "type.h"

#include <new>
#include <utility>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, u32 MaxElements>
class FixedVector : private Array<T, MaxElements>{
public:
    using Base = Array<T, MaxElements>;


public:
    using typename Base::value_type;
    using typename Base::size_type;
    using typename Base::difference_type;
    using typename Base::reference;
    using typename Base::const_reference;
    using typename Base::pointer;
    using typename Base::const_pointer;
    using typename Base::iterator;
    using typename Base::const_iterator;


public:
    static constexpr u32 s_MaxElements = MaxElements;


private:
    [[nodiscard]] static consteval b8 ResetSlotIsNoexcept(){
        if constexpr(MaxElements == 0u)
            return true;
        else if constexpr(requires(T& slot){ slot = T{}; })
            return noexcept(DeclVal<T&>() = T{});
        else if constexpr(requires(T& slot){ slot = static_cast<const T&>(T{}); })
            return noexcept(DeclVal<T&>() = static_cast<const T&>(T{}));
        else
            return true;
    }

    static constexpr void ResetSlot([[maybe_unused]] T& slot)noexcept(ResetSlotIsNoexcept()){
        if constexpr(MaxElements != 0u){
            if constexpr(requires(T& value){ value = T{}; })
                slot = T{};
            else if constexpr(requires(T& value){ value = static_cast<const T&>(T{}); })
                slot = static_cast<const T&>(T{});
        }
    }


public:
    FixedVector()noexcept(noexcept(Base()))
        : Base()
        , m_currentSize(0)
    {}
    FixedVector(usize size)
        : Base()
        , m_currentSize(0)
    {
        resize(size);
    }
    FixedVector(InitializerList<T> il)
        : m_currentSize(0)
    {
        for(const T& i : il)
            push_back(i);
    }


public:
    constexpr reference operator[](size_type pos){
        return at(pos);
    }

    constexpr const_reference operator[](size_type pos)const{
        return at(pos);
    }


public:
    constexpr reference at(size_type pos){
        requireIndex(pos);
        return Base::operator[](pos);
    }

    constexpr const_reference at(size_type pos)const{
        requireIndex(pos);
        return Base::operator[](pos);
    }


public:
    constexpr reference front(){ return at(0); }

    constexpr const_reference front()const{ return at(0); }


public:
    constexpr reference back(){
        requireNonEmpty(MakeNotNull("FixedVector back on empty vector"));
        return Base::operator[](m_currentSize - 1);
    }

    constexpr const_reference back()const{
        requireNonEmpty(MakeNotNull("FixedVector back on empty vector"));
        return Base::operator[](m_currentSize - 1);
    }


public:
    using Base::data;
    using Base::begin;
    using Base::cbegin;


public:
    constexpr iterator end()noexcept{ return iterator(begin()) + m_currentSize; }

    constexpr const_iterator end()const noexcept{ return cend(); }

    constexpr const_iterator cend()const noexcept{ return const_iterator(cbegin()) + m_currentSize; }

    constexpr b8 empty()const noexcept{ return m_currentSize == 0; }

    constexpr size_type size()const noexcept{ return m_currentSize; }

    constexpr size_type max_size()const noexcept{ return s_MaxElements; }

    constexpr void clear()noexcept(ResetSlotIsNoexcept()){
        while(m_currentSize != 0u){
            ResetSlot(data()[m_currentSize - 1u]);
            --m_currentSize;
        }
    }

    constexpr void fill(const T& value)noexcept(noexcept(DeclVal<T&>() = DeclVal<const T&>())){
        Base::fill(value);
        m_currentSize = s_MaxElements;
    }

    constexpr void swap(FixedVector& other)noexcept(noexcept(DeclVal<Base&>().swap(DeclVal<Base&>()))){
        Base::swap(other);
        Swap(m_currentSize, other.m_currentSize);
    }

    constexpr void push_back(const T& value){
        requireCapacity();
        *(data() + m_currentSize) = value;
        ++m_currentSize;
    }

    constexpr void push_back(T&& value){
        requireCapacity();
        *(data() + m_currentSize) = Move(value);
        ++m_currentSize;
    }

    constexpr void pop_back(){
        requireNonEmpty(MakeNotNull("FixedVector pop_back on empty vector"));
        ResetSlot(data()[m_currentSize - 1u]);
        --m_currentSize;
    }

    constexpr void resize(size_type newSize){
        FOUNDATION_ASSERT(newSize <= s_MaxElements);
        if(newSize > s_MaxElements)
            throw RuntimeException("FixedVector size exceeds capacity");

        const size_type lo = m_currentSize < newSize ? m_currentSize : newSize;
        const size_type hi = m_currentSize < newSize ? newSize : m_currentSize;
        for(size_type i = lo; i < hi; ++i)
            *(data() + i) = T{};

        m_currentSize = newSize;
    }

    template<typename... Args>
    constexpr reference emplace_back(Args&&... args){
        requireCapacity();
        T& slot = data()[m_currentSize];
        slot = T(Forward<Args>(args)...);
        ++m_currentSize;
        return slot;
    }


private:
    constexpr void requireIndex(const size_type pos)const{
        FOUNDATION_ASSERT(pos < m_currentSize);
        if(pos >= m_currentSize)
            throw RuntimeException("FixedVector index out of range");
    }

    constexpr void requireNonEmpty(const NotNull<const char*> message)const{
        FOUNDATION_ASSERT(m_currentSize > 0);
        if(m_currentSize == 0)
            throw RuntimeException(message.get());
    }

    constexpr void requireCapacity()const{
        FOUNDATION_ASSERT(m_currentSize < s_MaxElements);
        if(m_currentSize >= s_MaxElements)
            throw RuntimeException("FixedVector capacity exceeded");
    }


private:
    size_type m_currentSize = 0;
};


template<typename T, u32 MaxElements>
requires (
    (MaxElements > 0u)
    && IsTriviallyCopyable_V<T>
    && IsTriviallyDestructible_V<T>
    && std::is_nothrow_swappable_v<T>
)
class FixedVector<T, MaxElements>{
public:
    using value_type = T;
    using size_type = usize;
    using difference_type = ptrdiff_t;
    using reference = T&;
    using const_reference = const T&;
    using pointer = T*;
    using const_pointer = const T*;
    using iterator = T*;
    using const_iterator = const T*;


public:
    static constexpr u32 s_MaxElements = MaxElements;


public:
    FixedVector()noexcept
        : m_currentSize(0)
    {}
    FixedVector(usize size)
        : m_currentSize(0)
    {
        resize(size);
    }
    FixedVector(InitializerList<T> il)
        : m_currentSize(0)
    {
        for(const T& i : il)
            push_back(i);
    }
    FixedVector(const FixedVector&)noexcept = default;
    FixedVector(FixedVector&&)noexcept = default;


public:
    FixedVector& operator=(const FixedVector&)noexcept = default;
    FixedVector& operator=(FixedVector&&)noexcept = default;
    reference operator[](size_type pos){
        return at(pos);
    }

    const_reference operator[](size_type pos)const{
        return at(pos);
    }


public:
    reference at(size_type pos){
        requireIndex(pos);
        return *Launder(reinterpret_cast<pointer>(m_storage + pos * sizeof(T)));
    }

    const_reference at(size_type pos)const{
        requireIndex(pos);
        return *Launder(reinterpret_cast<const_pointer>(m_storage + pos * sizeof(T)));
    }


public:
    reference front(){ return at(0); }

    const_reference front()const{ return at(0); }


public:
    reference back(){
        requireNonEmpty(MakeNotNull("FixedVector back on empty vector"));
        return *Launder(reinterpret_cast<pointer>(m_storage + (m_currentSize - 1u) * sizeof(T)));
    }

    const_reference back()const{
        requireNonEmpty(MakeNotNull("FixedVector back on empty vector"));
        return *Launder(reinterpret_cast<const_pointer>(m_storage + (m_currentSize - 1u) * sizeof(T)));
    }


public:
    pointer data()noexcept{ return Launder(reinterpret_cast<pointer>(m_storage)); }

    const_pointer data()const noexcept{ return Launder(reinterpret_cast<const_pointer>(m_storage)); }

    iterator begin()noexcept{ return data(); }

    const_iterator begin()const noexcept{ return data(); }

    const_iterator cbegin()const noexcept{ return data(); }


public:
    iterator end()noexcept{ return data() + m_currentSize; }

    const_iterator end()const noexcept{ return cend(); }

    const_iterator cend()const noexcept{ return cbegin() + m_currentSize; }

    constexpr b8 empty()const noexcept{ return m_currentSize == 0; }

    constexpr size_type size()const noexcept{ return m_currentSize; }

    constexpr size_type max_size()const noexcept{ return s_MaxElements; }

    void clear()noexcept{
        m_currentSize = 0u;
    }

    void fill(const T& value)noexcept{
        for(size_type i = 0u; i < s_MaxElements; ++i)
            ::new (static_cast<void*>(m_storage + i * sizeof(T))) T(value);
        m_currentSize = s_MaxElements;
    }

    void swap(FixedVector& other)noexcept{
        if(this == &other)
            return;
        const size_type minSize = (m_currentSize < other.m_currentSize) ? m_currentSize : other.m_currentSize;
        pointer lhs = data();
        pointer rhs = other.data();
        for(size_type i = 0u; i < minSize; ++i){
            using std::swap;
            swap(lhs[i], rhs[i]);
        }
        if(m_currentSize < other.m_currentSize){
            FOUNDATION_MEMCPY(m_storage + minSize * sizeof(T), sizeof(m_storage) - minSize * sizeof(T), other.m_storage + minSize * sizeof(T), (other.m_currentSize - minSize) * sizeof(T));
        }
        else if(other.m_currentSize < m_currentSize){
            FOUNDATION_MEMCPY(other.m_storage + minSize * sizeof(T), sizeof(m_storage) - minSize * sizeof(T), m_storage + minSize * sizeof(T), (m_currentSize - minSize) * sizeof(T));
        }
        Swap(m_currentSize, other.m_currentSize);
    }

    void push_back(const T& value){
        requireCapacity();
        ::new (static_cast<void*>(m_storage + m_currentSize * sizeof(T))) T(value);
        ++m_currentSize;
    }

    void push_back(T&& value){
        requireCapacity();
        ::new (static_cast<void*>(m_storage + m_currentSize * sizeof(T))) T(Move(value));
        ++m_currentSize;
    }

    void pop_back(){
        requireNonEmpty(MakeNotNull("FixedVector pop_back on empty vector"));
        --m_currentSize;
    }

    void resize(size_type newSize){
        FOUNDATION_ASSERT(newSize <= s_MaxElements);
        if(newSize > s_MaxElements)
            throw RuntimeException("FixedVector size exceeds capacity");

        for(size_type i = m_currentSize; i < newSize; ++i)
            ::new (static_cast<void*>(m_storage + i * sizeof(T))) T{};

        m_currentSize = newSize;
    }

    template<typename... Args>
    reference emplace_back(Args&&... args){
        requireCapacity();
        pointer slot = ::new (static_cast<void*>(m_storage + m_currentSize * sizeof(T))) T(Forward<Args>(args)...);
        ++m_currentSize;
        return *slot;
    }


private:
    constexpr void requireIndex(const size_type pos)const{
        FOUNDATION_ASSERT(pos < m_currentSize);
        if(pos >= m_currentSize)
            throw RuntimeException("FixedVector index out of range");
    }

    constexpr void requireNonEmpty(const NotNull<const char*> message)const{
        FOUNDATION_ASSERT(m_currentSize > 0);
        if(m_currentSize == 0)
            throw RuntimeException(message.get());
    }

    constexpr void requireCapacity()const{
        FOUNDATION_ASSERT(m_currentSize < s_MaxElements);
        if(m_currentSize >= s_MaxElements)
            throw RuntimeException("FixedVector capacity exceeded");
    }


private:
    alignas(T) u8 m_storage[sizeof(T) * MaxElements];
    size_type m_currentSize = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

