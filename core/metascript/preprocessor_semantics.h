// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <global/source_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace PreprocessorDirectiveKind{
    enum Enum : u8{
        Unknown = 0u,
        If,
        Ifdef,
        Ifndef,
        Elif,
        Else,
        Endif,
        Define,
        Undef,
        Include,
        IncludeGenerated,
        Error,
    };
};


class PreprocessorSemantics final{
private:
    struct DirectiveEntry{
        MStringView text;
        PreprocessorDirectiveKind::Enum kind;
    };
    struct BoolLiteralEntry{
        MStringView text;
        i64 value;
    };
    struct IncludeExtensionEntry{
        MStringView ext;
        b8 requiresAllowNwb = false;
        b8 requiresShaderFragment = false;
    };

    inline static constexpr Array<DirectiveEntry, 11> s_Directives = {{
        { "if",                PreprocessorDirectiveKind::If },
        { "ifdef",             PreprocessorDirectiveKind::Ifdef },
        { "ifndef",            PreprocessorDirectiveKind::Ifndef },
        { "elif",              PreprocessorDirectiveKind::Elif },
        { "else",              PreprocessorDirectiveKind::Else },
        { "endif",             PreprocessorDirectiveKind::Endif },
        { "define",            PreprocessorDirectiveKind::Define },
        { "undef",             PreprocessorDirectiveKind::Undef },
        { "include",           PreprocessorDirectiveKind::Include },
        { "include_generated", PreprocessorDirectiveKind::IncludeGenerated },
        { "error",             PreprocessorDirectiveKind::Error },
    }};
    inline static constexpr Array<BoolLiteralEntry, 2> s_BoolLiterals = {{
        { "true",  1 },
        { "false", 0 },
    }};
    inline static constexpr Array<MStringView, 4> s_RawStringPrefixes = {{
        "L",
        "u",
        "U",
        "u8",
    }};
    inline static constexpr Array<IncludeExtensionEntry, 4> s_IncludeExtensions = {{
        { ".adhd",    false, false },
        { ".nwb",     true,  false },
        { ".surface", false, true },
        { ".bxdf",    false, true },
    }};


public:
    inline static constexpr MStringView s_DefinedOperator = "defined";
    inline static constexpr MStringView s_VariadicArgsMacro = "__VA_ARGS__";
    inline static constexpr MStringView s_VariadicEllipsis = "...";
    inline static constexpr MStringView s_DefaultDefinedMacroBody = "1";
    inline static constexpr MStringView s_RootFileKey = "<root>";
    inline static constexpr MStringView s_DebugConfigMacro = "NWB_DEBUG";
    inline static constexpr MStringView s_OptimizeConfigMacro = "NWB_OPTIMIZE";
    inline static constexpr MStringView s_FinalConfigMacro = "NWB_FINAL";


public:
    [[nodiscard]] static constexpr PreprocessorDirectiveKind::Enum ParseDirectiveKind(const MStringView text)noexcept{
        for(const DirectiveEntry& entry : s_Directives){
            if(text == entry.text)
                return entry.kind;
        }
        return PreprocessorDirectiveKind::Unknown;
    }

    [[nodiscard]] static constexpr b8 TryParseBoolLiteral(const MStringView text, i64& outValue)noexcept{
        for(const BoolLiteralEntry& entry : s_BoolLiterals){
            if(text == entry.text){
                outValue = entry.value;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsValidRawStringEncodingPrefix(const MStringView prefix)noexcept{
        if(prefix.empty())
            return true;
        for(const MStringView allowedPrefix : s_RawStringPrefixes){
            if(prefix == allowedPrefix)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsAllowedIncludePath(const MStringView path, const b8 allowNwbInclude, const b8 allowShaderFragmentIncludes = false)noexcept{
        for(const IncludeExtensionEntry& entry : s_IncludeExtensions){
            if((!entry.requiresAllowNwb || allowNwbInclude) && (!entry.requiresShaderFragment || allowShaderFragmentIncludes)){
                if(path.size() > entry.ext.size() && path.ends_with(entry.ext))
                    return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr usize SkipDefinedOperand(const MStringView source, usize index)noexcept{
        while(index < source.size() && (source[index] == ' ' || source[index] == '\t'))
            ++index;
        if(index < source.size() && source[index] == '('){
            ++index;
            while(index < source.size() && source[index] != ')')
                ++index;
            if(index < source.size())
                ++index;
        }
        else if(index < source.size() && IsAsciiIdentifierStart(source[index])){
            while(index < source.size() && IsAsciiIdentifierChar(source[index]))
                ++index;
        }
        return index;
    }

    [[nodiscard]] static constexpr usize SkipPreprocessorNumber(const MStringView text, usize index, const b8 allowSignedExponent)noexcept{
        while(index < text.size()){
            const MChar ch = text[index];
            if(allowSignedExponent && (ch == 'e' || ch == 'E' || ch == 'p' || ch == 'P') && index + 1u < text.size() && (text[index + 1u] == '+' || text[index + 1u] == '-')){
                index += 2u;
                continue;
            }
            if(ch == '\'' && index + 1u < text.size() && (IsAsciiDigit(text[index + 1u]) || IsAsciiIdentifierChar(text[index + 1u]))){
                index += 2u;
                continue;
            }
            if(IsAsciiDigit(ch) || IsAsciiIdentifierChar(ch) || ch == '.'){
                ++index;
                continue;
            }
            break;
        }
        return index;
    }

    [[nodiscard]] static constexpr b8 TryParseRawStringOpening(const MStringView text, const usize quoteIndex, MStringView& outDelimiter)noexcept{
        if(quoteIndex == 0u || quoteIndex >= text.size() || text[quoteIndex] != '"' || text[quoteIndex - 1u] != 'R')
            return false;

        usize prefixStart = quoteIndex - 1u;
        while(prefixStart > 0u && IsAsciiIdentifierChar(text[prefixStart - 1u]))
            --prefixStart;

        const MStringView prefix = text.substr(prefixStart, (quoteIndex - 1u) - prefixStart);
        if(!IsValidRawStringEncodingPrefix(prefix))
            return false;

        const usize delimStart = quoteIndex + 1u;
        usize cursor = delimStart;
        while(cursor < text.size() && (cursor - delimStart) <= 16u){
            const MChar c = text[cursor];
            if(c == '('){
                outDelimiter = text.substr(delimStart, cursor - delimStart);
                return true;
            }
            if(c == ')' || c == '\\' || c == '"' || c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r' || c == '\n')
                return false;
            ++cursor;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 FindRawStringClosing(const MStringView text, const usize searchStart, const MStringView delimiter, usize& outAfterCloseQuote)noexcept{
        const usize closeSeqLen = delimiter.size() + 2u;
        if(searchStart + closeSeqLen > text.size())
            return false;
        for(usize pos = searchStart; pos + closeSeqLen <= text.size(); ++pos){
            if(text[pos] == ')' && text[pos + 1u + delimiter.size()] == '"' && text.substr(pos + 1u, delimiter.size()) == delimiter){
                outAfterCloseQuote = pos + closeSeqLen;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 TrySkipRawStringLiteral(const MStringView text, const usize quoteIndex, usize& outNextIndex, b8& outUnterminated)noexcept{
        outUnterminated = false;
        MStringView rawDelim;
        if(!TryParseRawStringOpening(text, quoteIndex, rawDelim))
            return false;
        const usize bodyStart = quoteIndex + 1u + rawDelim.size() + 1u;
        if(!FindRawStringClosing(text, bodyStart, rawDelim, outNextIndex)){
            outNextIndex = text.size();
            outUnterminated = true;
        }
        return true;
    }

    [[nodiscard]] static b8 AdvancePreprocessorScanStep(const MStringView text, usize& index, const usize digitGuardStart, const b8 stopAtLineComment, b8& outHitTerminator)noexcept{
        outHitTerminator = false;
        const MChar ch = text[index];
        if(ch == '\'' && index > digitGuardStart && (IsAsciiDigit(text[index - 1u]) || IsAsciiIdentifierChar(text[index - 1u]))){
            ++index;
            return true;
        }
        if(ch == '"'){
            usize afterClose = 0u;
            b8 unterminated = false;
            if(TrySkipRawStringLiteral(text, index, afterClose, unterminated)){
                index = afterClose;
                outHitTerminator = unterminated;
                return true;
            }
        }
        if(ch == '"' || ch == '\''){
            index = SkipQuotedLiteral(text, index);
            return true;
        }
        if(stopAtLineComment && index + 1u < text.size() && ch == '/' && text[index + 1u] == '/'){
            outHitTerminator = true;
            return true;
        }
        if(index + 1u < text.size() && ch == '/' && text[index + 1u] == '*'){
            const usize closeComment = text.find("*/", index + 2u);
            if(closeComment == MStringView::npos)
                outHitTerminator = true;
            else
                index = closeComment + 2u;
            return true;
        }
        return false;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

