// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <global/expected.h>
#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class LiteralDecoder final{
public:
    template<usize N>
    [[nodiscard]] static Expected<MStringView> RemoveDigitSeparators(const MStringView text, MChar (&buffer)[N])noexcept{
        usize length = 0u;
        for(const MChar digit : text){
            if(digit == '\'')
                continue;
            if(length + 1u >= N)
                return MakeUnexpected(Failure{});
            buffer[length++] = digit;
        }
        if(length == 0u)
            return MakeUnexpected(Failure{});
        buffer[length] = '\0';
        return MStringView(buffer, length);
    }

    [[nodiscard]] static constexpr b8 IsIntegerLiteralSuffixChar(const MChar c)noexcept{
        return c == 'u' || c == 'U' || c == 'l' || c == 'L';
    }

    [[nodiscard]] static constexpr Expected<b8> TryParseBoolLiteral(const MStringView text)noexcept{
        if(text == "true")
            return true;
        if(text == "false")
            return false;
        return MakeUnexpected(Failure{});
    }

    [[nodiscard]] static constexpr Expected<MChar> TryDecodeSimpleEscapeChar(const MChar esc)noexcept{
        struct SimpleEscapePair{
            MChar escapeChar;
            MChar decodedChar;
        };
        constexpr Array<SimpleEscapePair, 11> s_SimpleEscapes = {{
            { 'n',  '\n' },
            { 'r',  '\r' },
            { 't',  '\t' },
            { '\\', '\\' },
            { '\'', '\'' },
            { '"',  '"'  },
            { '?',  '?'  },
            { 'a',  '\a' },
            { 'b',  '\b' },
            { 'f',  '\f' },
            { 'v',  '\v' },
        }};
        for(const SimpleEscapePair& pair : s_SimpleEscapes){
            if(pair.escapeChar == esc)
                return pair.decodedChar;
        }
        return MakeUnexpected(Failure{});
    }

    [[nodiscard]] static constexpr Expected<i64> TryDecodeCharLiteral(const MStringView text)noexcept{
        if(text.size() < 3u || text.front() != '\'' || text.back() != '\'')
            return MakeUnexpected(Failure{});
        if(text[1] != '\\'){
            if(text.size() != 3u)
                return MakeUnexpected(Failure{});
            return static_cast<i64>(static_cast<u8>(text[1]));
        }
        if(text.size() < 4u)
            return MakeUnexpected(Failure{});

        if(const auto decoded = TryDecodeSimpleEscapeChar(text[2])){
            if(text.size() != 4u)
                return MakeUnexpected(Failure{});
            return static_cast<i64>(static_cast<u8>(*decoded));
        }

        switch(text[2]){
        case 'x':
        case 'X':
        case 'u':
        case 'U':{
            if(text.size() <= 4u)
                return MakeUnexpected(Failure{});
            u64 val = 0u;
            for(usize i = 3u; i + 1u < text.size(); ++i){
                const MChar ch = text[i];
                if(!IsHexDigit(ch) || val > (Limit<u64>::s_Max >> 4u))
                    return MakeUnexpected(Failure{});
                val = (val << 4u) | static_cast<u64>(HexDigitValue(ch));
            }
            if((text[2] == 'u' || text[2] == 'U') && !(val <= s_UnicodeMaxCodePoint && IsUnicodeScalarValue(static_cast<u32>(val))))
                return MakeUnexpected(Failure{});
            return static_cast<i64>(val);
        }
        default:
            if(IsOctalDigit(text[2])){
                u64 val = 0u;
                for(usize i = 2u; i + 1u < text.size(); ++i){
                    if(!IsOctalDigit(text[i]) || val > (Limit<u64>::s_Max >> 3u))
                        return MakeUnexpected(Failure{});
                    val = (val << 3u) | static_cast<u64>(text[i] - '0');
                }
                return static_cast<i64>(val);
            }
            return MakeUnexpected(Failure{});
        }
    }

    [[nodiscard]] static constexpr Expected<u64> TryParseUnsignedIntegerLiteral(MStringView text)noexcept{
        text = TrimView(text);
        if(text.empty())
            return MakeUnexpected(Failure{});

        if(text.size() >= 3u && text.front() == '\'' && text.back() == '\''){
            const auto character = TryDecodeCharLiteral(text);
            if(!character)
                return MakeUnexpected(character.error());
            return static_cast<u64>(*character);
        }

        while(!text.empty() && IsIntegerLiteralSuffixChar(text.back()))
            text.remove_suffix(1u);
        if(text.empty())
            return MakeUnexpected(Failure{});

        const auto tryParseShiftedRadix = [&](const u32 shift, auto isDigitFn, auto digitValueFn)noexcept -> Expected<u64>{
            u64 val = 0u;
            b8 hasDigit = false;
            for(usize i = 2u; i < text.size(); ++i){
                const MChar ch = text[i];
                if(ch == '\'')
                    continue;
                if(!isDigitFn(ch) || val > (Limit<u64>::s_Max >> shift))
                    return MakeUnexpected(Failure{});
                hasDigit = true;
                val = (val << shift) | static_cast<u64>(digitValueFn(ch));
            }
            if(!hasDigit)
                return MakeUnexpected(Failure{});
            return val;
        };

        if(text.size() > 2u && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
            return tryParseShiftedRadix(4u, [](const MChar ch)noexcept{ return IsHexDigit(ch); }, [](const MChar ch)noexcept{ return HexDigitValue(ch); });

        if(text.size() > 2u && text[0] == '0' && (text[1] == 'b' || text[1] == 'B'))
            return tryParseShiftedRadix(1u, [](const MChar ch)noexcept{ return IsBinaryDigit(ch); }, [](const MChar ch)noexcept{ return ch - '0'; });

        u64 val = 0u;
        b8 hasDigit = false;
        for(usize i = 0u; i < text.size(); ++i){
            const MChar ch = text[i];
            if(ch == '\'')
                continue;
            if(!IsAsciiDigit(ch))
                return MakeUnexpected(Failure{});
            hasDigit = true;
            const u64 digit = static_cast<u64>(ch - '0');
            if(val > (Limit<u64>::s_Max - digit) / 10u)
                return MakeUnexpected(Failure{});
            val = val * 10u + digit;
        }
        if(!hasDigit)
            return MakeUnexpected(Failure{});
        return val;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

