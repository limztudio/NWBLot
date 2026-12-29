// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/string_view.h>
#include <global/hash_utils.h>

#include <cstring>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuVariantString{
    using value_type = char;
    using view_type = AStringView;

    static constexpr usize s_StorageBytes = 512u;
    static constexpr usize s_MaxLength = 509u;


    char m_storage[s_MaxLength + 1u]{};
    u16 m_size = 0u;


    constexpr GpuVariantString()noexcept = default;
    constexpr explicit GpuVariantString(const AStringView text)noexcept{
        if(!assign(text))
            clear();
    }
    constexpr GpuVariantString(const char* text)noexcept{
        if(!assign(text))
            clear();
    }


    constexpr void clear()noexcept{
        m_size = 0u;
        m_storage[0u] = '\0';
    }

    [[nodiscard]] constexpr b8 assign(const char* text)noexcept{
        return text == nullptr ? (clear(), true) : assign(AStringView(text));
    }

    [[nodiscard]] constexpr b8 assign(const AStringView text)noexcept{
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
            if(text[i] == '\0'){
                clear();
                return false;
            }
            m_storage[i] = text[i];
        }
        m_size = static_cast<u16>(textSize);
        m_storage[m_size] = '\0';
        return true;
    }

    [[nodiscard]] constexpr AStringView view()const noexcept{
        return AStringView(m_storage, m_size);
    }

    [[nodiscard]] constexpr operator AStringView()const noexcept{
        return view();
    }

    [[nodiscard]] constexpr explicit operator b8()const noexcept{
        return m_size != 0u;
    }

    [[nodiscard]] constexpr const char* c_str()const noexcept{
        return m_storage;
    }

    [[nodiscard]] constexpr const char* data()const noexcept{
        return m_storage;
    }

    [[nodiscard]] constexpr usize size()const noexcept{
        return m_size;
    }

    [[nodiscard]] constexpr b8 empty()const noexcept{
        return m_size == 0u;
    }

    [[nodiscard]] constexpr usize find(const AStringView needle, const usize pos = 0u)const noexcept{
        return view().find(needle, pos);
    }

    [[nodiscard]] constexpr usize find(const char ch, const usize pos = 0u)const noexcept{
        return view().find(ch, pos);
    }
};

static_assert(sizeof(GpuVariantString) == GpuVariantString::s_StorageBytes, "GpuVariantString must stay 512 bytes");
static_assert(alignof(GpuVariantString) == 2u, "GpuVariantString alignment must stay 2 bytes");

[[nodiscard]] inline constexpr b8 operator==(const GpuVariantString& lhs, const GpuVariantString& rhs)noexcept{
    return lhs.view() == rhs.view();
}

[[nodiscard]] inline constexpr b8 operator!=(const GpuVariantString& lhs, const GpuVariantString& rhs)noexcept{
    return !(lhs == rhs);
}

[[nodiscard]] inline constexpr b8 operator==(const GpuVariantString& lhs, const AStringView rhs)noexcept{
    return lhs.view() == rhs;
}

[[nodiscard]] inline constexpr b8 operator!=(const GpuVariantString& lhs, const AStringView rhs)noexcept{
    return !(lhs == rhs);
}

[[nodiscard]] inline constexpr b8 operator==(const AStringView lhs, const GpuVariantString& rhs)noexcept{
    return lhs == rhs.view();
}

[[nodiscard]] inline constexpr b8 operator!=(const AStringView lhs, const GpuVariantString& rhs)noexcept{
    return !(lhs == rhs);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

