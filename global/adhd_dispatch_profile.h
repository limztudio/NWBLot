// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "numeric_text.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AdhdDispatchProfile{
    struct Limits{
        u32 resident = 64u;
        u32 staged = 1024u;
    };


    Limits direct;
    Limits graph;
    b8 calibrated = false;


    [[nodiscard]] static AdhdDispatchProfile Parse(AStringView text, const Array<u8, 16u>& uuid, const u32 driverVersion)noexcept{
        constexpr AStringView s_Prefix = "v1:";
        constexpr AStringView s_Hex = "0123456789abcdef";
        if(!text.starts_with(s_Prefix))
            return {};
        text.remove_prefix(s_Prefix.size());
        if(text.size() < uuid.size() * 2u + 1u)
            return {};
        b8 nonzero = false;
        for(const u8 byte : uuid){
            if(text[0] != s_Hex[byte >> 4u] || text[1] != s_Hex[byte & 15u])
                return {};
            nonzero = nonzero || byte != 0u;
            text.remove_prefix(2u);
        }
        if(!nonzero || text.front() != ':')
            return {};
        text.remove_prefix(1u);

        Array<u32, 5u> fields{};
        for(usize i = 0u; i < fields.size(); ++i){
            const usize sep = text.find(':');
            if((sep == AStringView::npos) != (i + 1u == fields.size()))
                return {};
            const auto value = ParseU64(text.substr(0u, sep));
            if(!value.has_value() || value.value() > (i == 0u ? Limit<u32>::s_Max : 65536u))
                return {};
            fields[i] = static_cast<u32>(value.value());
            if(sep != AStringView::npos)
                text.remove_prefix(sep + 1u);
        }
        if(fields[0] != driverVersion || fields[1] > fields[2] || fields[3] > fields[4])
            return {};
        return { { fields[1], fields[2] }, { fields[3], fields[4] }, true };
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

