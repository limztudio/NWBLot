// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "assert.h"
#include "basic_string.h"
#include "limit.h"
#include "numeric_text.h"
#include "text_utils.h"

#include <functional>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CharT>
class BasicCompactString{
public:
    using value_type = CharT;
    using view_type = BasicStringView<value_type>;


public:
    static constexpr usize s_StorageBytes = 256;
    static constexpr usize s_LengthBytes = sizeof(u8);
    static constexpr usize s_UsableBytes = s_StorageBytes - s_LengthBytes;
    static constexpr usize s_BufferLength = s_UsableBytes / sizeof(value_type);
    static constexpr usize s_BufferBytes = s_BufferLength * sizeof(value_type);
    static constexpr usize s_MaxLength = s_BufferLength - 1;
    static constexpr usize s_NPos = Limit<usize>::s_Max;


public:
    static_assert(s_BufferLength > 0, "BasicCompactString requires storage for at least one null terminator");


public:
    constexpr BasicCompactString()noexcept(IsArithmetic_V<value_type>)
        : m_storage{}
        , m_size(0)
    {}
    BasicCompactString(const value_type* text)noexcept(IsArithmetic_V<value_type>)
        : m_storage{}
        , m_size(0)
    {
        if(!assign(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString initialization exceeded capacity"));
            clear();
        }
    }
    explicit BasicCompactString(const view_type text)noexcept(IsArithmetic_V<value_type>)
        : m_storage{}
        , m_size(0)
    {
        if(!assign(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString initialization exceeded capacity"));
            clear();
        }
    }


public:
    [[nodiscard]] explicit operator b8()const noexcept{
        return !empty();
    }

    [[nodiscard]] operator view_type()const noexcept{
        return view();
    }

    BasicCompactString& operator+=(const value_type* text)noexcept(noexcept(append(text))){
        if(!append(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString append exceeded capacity"));
        }
        return *this;
    }

    BasicCompactString& operator+=(const view_type text)noexcept(noexcept(append(text))){
        if(!append(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString append exceeded capacity"));
        }
        return *this;
    }

    template<typename ArenaT>
    BasicCompactString& operator+=(const BasicString<value_type, ArenaT>& text)noexcept(noexcept(append(text))){
        if(!append(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString append exceeded capacity"));
        }
        return *this;
    }

    BasicCompactString& operator+=(const BasicCompactString& text)noexcept(noexcept(append(text))){
        if(!append(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString append exceeded capacity"));
        }
        return *this;
    }

    BasicCompactString& operator+=(const value_type ch)noexcept(noexcept(pushBack(ch))){
        if(!pushBack(ch)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString append exceeded capacity"));
        }
        return *this;
    }

    [[nodiscard]] const value_type& operator[](const usize index)const noexcept{
        FOUNDATION_ASSERT(index < m_size);
        return m_storage[index];
    }


public:
    template<typename ArenaT>
    explicit BasicCompactString(const BasicString<value_type, ArenaT>& text)noexcept(IsArithmetic_V<value_type>)
        : m_storage{}
        , m_size(0)
    {
        if(!assign(text)){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("BasicCompactString initialization exceeded capacity"));
            clear();
        }
    }


public:
    [[nodiscard]] b8 assign(const value_type* text)noexcept(IsArithmetic_V<value_type>){
        return text == nullptr ? clearAndReturn(true) : assign(view_type(text));
    }

    [[nodiscard]] b8 assign(const view_type text)noexcept(IsArithmetic_V<value_type>){
        const usize textSize = text.size();
        if(text.empty()){
            clear();
            return true;
        }
        if(textSize > s_MaxLength){
            clear();
            return false;
        }

        for(usize i = 0u; i < textSize; ++i){
            if(text[i] == value_type{}){
                clear();
                return false;
            }
            m_storage[i] = Canonicalize(text[i]);
        }
        m_size = static_cast<u8>(textSize);
        m_storage[m_size] = value_type{};
        return true;
    }

    template<typename ArenaT>
    [[nodiscard]] b8 assign(const BasicString<value_type, ArenaT>& text)noexcept(IsArithmetic_V<value_type>){
        return assign(view_type(text.data(), text.size()));
    }

    [[nodiscard]] b8 append(const value_type* text)noexcept(IsArithmetic_V<value_type>){
        return text == nullptr ? true : append(view_type(text));
    }

    [[nodiscard]] b8 append(const view_type text)noexcept(IsArithmetic_V<value_type>){
        const usize textSize = text.size();
        if(text.empty())
            return true;
        if(textSize > remainingCapacity())
            return false;

        const u8 oldSize = m_size;
        for(usize i = 0u; i < textSize; ++i){
            if(text[i] == value_type{}){
                m_storage[oldSize] = value_type{};
                return false;
            }
            m_storage[m_size + i] = Canonicalize(text[i]);
        }
        m_size = static_cast<u8>(m_size + textSize);
        m_storage[m_size] = value_type{};
        return true;
    }

    template<typename ArenaT>
    [[nodiscard]] b8 append(const BasicString<value_type, ArenaT>& text)noexcept(IsArithmetic_V<value_type>){
        return append(view_type(text.data(), text.size()));
    }

    [[nodiscard]] b8 append(const BasicCompactString& text)noexcept(IsArithmetic_V<value_type>){
        return append(text.view());
    }

    [[nodiscard]] b8 pushBack(const value_type ch)noexcept(IsArithmetic_V<value_type>){
        if(ch == value_type{} || remainingCapacity() == 0)
            return false;

        m_storage[m_size] = Canonicalize(ch);
        ++m_size;
        m_storage[m_size] = value_type{};
        return true;
    }

    void clear()noexcept(IsArithmetic_V<value_type>){
        m_size = 0;
        m_storage[0] = value_type{};
    }


public:
    [[nodiscard]] b8 empty()const noexcept{
        return m_size == 0;
    }


public:
    [[nodiscard]] usize size()const noexcept{
        return m_size;
    }

    [[nodiscard]] constexpr usize capacity()const noexcept{
        return s_MaxLength;
    }

    [[nodiscard]] constexpr usize max_size()const noexcept{
        return capacity();
    }

    [[nodiscard]] usize remainingCapacity()const noexcept{
        return s_MaxLength - m_size;
    }

    [[nodiscard]] view_type view()const noexcept{
        return view_type(m_storage, m_size);
    }

    [[nodiscard]] usize find(const view_type text, const usize pos = 0u)const noexcept{
        return view().find(text, pos);
    }

    [[nodiscard]] usize find(const value_type ch, const usize pos = 0u)const noexcept{
        return view().find(ch, pos);
    }

    [[nodiscard]] const value_type& front()const noexcept{
        FOUNDATION_ASSERT(!empty());
        return m_storage[0u];
    }

    [[nodiscard]] const value_type& back()const noexcept{
        FOUNDATION_ASSERT(!empty());
        return m_storage[m_size - 1u];
    }


public:
    [[nodiscard]] const value_type* c_str()const noexcept{
        return m_storage;
    }

    [[nodiscard]] const value_type* data()const noexcept{
        return m_storage;
    }

    [[nodiscard]] const value_type* cursor()const noexcept{
        return m_storage + m_size;
    }

    [[nodiscard]] BasicCompactString substr(const usize pos = 0u, const usize count = s_NPos)const noexcept(IsArithmetic_V<value_type>){
        BasicCompactString result;
        if(pos >= m_size)
            return result;

        const usize remaining = m_size - pos;
        const usize copiedCount = count == s_NPos || count > remaining ? remaining : count;

        FOUNDATION_MEMCPY(result.m_storage, copiedCount * sizeof(value_type), m_storage + pos, copiedCount * sizeof(value_type));
        result.m_size = static_cast<u8>(copiedCount);
        result.m_storage[result.m_size] = value_type{};
        return result;
    }


public:
    void push_back(const value_type ch)noexcept(noexcept(*this += ch)){
        *this += ch;
    }


private:
    [[nodiscard]] b8 clearAndReturn(const b8 value)noexcept(IsArithmetic_V<value_type>){
        clear();
        return value;
    }


private:
    value_type m_storage[s_BufferLength];
    u8 m_size;
};

using ACompactString = BasicCompactString<char>;
using WCompactString = BasicCompactString<wchar>;

static_assert(sizeof(ACompactString) == ACompactString::s_StorageBytes, "ACompactString must stay 256 bytes");
static_assert(sizeof(WCompactString) == WCompactString::s_StorageBytes, "WCompactString must stay 256 bytes");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline Expected<void, ErrorCode> FormatI64Into(const i64 value, ACompactString& output)noexcept{
    Array<char, s_DecimalTextBufferBytes> buffer;
    const auto formatted = FormatI64(value, buffer);
    if(!formatted)
        return MakeUnexpected(formatted.error());
    if(!output.assign(*formatted))
        return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
    return {};
}

[[nodiscard]] inline Expected<void, ErrorCode> FormatF64Into(const f64 value, ACompactString& output)noexcept{
    Array<char, s_DecimalTextBufferBytes> buffer;
    const auto formatted = FormatF64(value, buffer);
    if(!formatted)
        return MakeUnexpected(formatted.error());
    if(!output.assign(*formatted))
        return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CharT>
[[nodiscard]] inline b8 operator==(const BasicCompactString<CharT>& lhs, const BasicCompactString<CharT>& rhs)noexcept(IsArithmetic_V<CharT>){
    return lhs.view() == rhs.view();
}

template<typename CharT>
[[nodiscard]] inline b8 operator!=(const BasicCompactString<CharT>& lhs, const BasicCompactString<CharT>& rhs)noexcept(IsArithmetic_V<CharT>){
    return !(lhs == rhs);
}

template<typename CharT>
[[nodiscard]] inline b8 operator<(const BasicCompactString<CharT>& lhs, const BasicCompactString<CharT>& rhs)noexcept(IsArithmetic_V<CharT>){
    return lhs.view() < rhs.view();
}

template<typename CharT>
[[nodiscard]] inline BasicCompactString<CharT> operator+(BasicCompactString<CharT> lhs, const CharT* rhs)noexcept(IsArithmetic_V<CharT>){
    lhs += rhs;
    return lhs;
}

template<typename CharT>
[[nodiscard]] inline BasicCompactString<CharT> operator+(BasicCompactString<CharT> lhs, const BasicStringView<CharT> rhs)noexcept(IsArithmetic_V<CharT>){
    lhs += rhs;
    return lhs;
}

template<typename CharT, typename ArenaT>
[[nodiscard]] inline BasicCompactString<CharT> operator+(BasicCompactString<CharT> lhs, const BasicString<CharT, ArenaT>& rhs)noexcept(IsArithmetic_V<CharT>){
    lhs += rhs;
    return lhs;
}

template<typename CharT>
[[nodiscard]] inline BasicCompactString<CharT> operator+(BasicCompactString<CharT> lhs, const BasicCompactString<CharT>& rhs)noexcept(IsArithmetic_V<CharT>){
    lhs += rhs;
    return lhs;
}

template<typename CharT>
[[nodiscard]] inline BasicCompactString<CharT> operator+(BasicCompactString<CharT> lhs, const CharT rhs)noexcept(IsArithmetic_V<CharT>){
    lhs += rhs;
    return lhs;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace std{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CharT>
struct hash<BasicCompactString<CharT>>{
    usize operator()(const BasicCompactString<CharT>& value)const noexcept(noexcept(hash<BasicStringView<CharT>>{}(value.view()))){
        return hash<BasicStringView<CharT>>{}(value.view());
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

