// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "parser.h"
#include "preprocessor_includes.h"
#include "preprocessor_semantics.h"

#include <core/alloc/scratch.h>

#include <global/source_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct PreprocessorMacro{
    MString name;
    MVector<MString> parameters;
    MString body;
    u64 defineSeq = 0u;
    b8 isFunctionLike = false;
    b8 isVariadic = false;


public:
    explicit PreprocessorMacro(MetaArena& arena)noexcept
        : name(arena)
        , parameters(arena)
        , body(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Preprocessor final{
    friend class PreprocessorIncludes;


public:
    using IncludedByteRange = PreprocessorIncludes::IncludedByteRange;


private:
    struct ConditionalFrame{
        u32 line = 1;
        b8 parentActive = true;
        b8 branchTaken = false;
        b8 currentActive = true;
        b8 seenElse = false;
    };

    struct ActiveFileFrame{
        MStringView fileKey;
        u64 minOwnMacroSeq = 0u;
    };


public:
    struct MacroFilter{
        Array<u8, 256u> firstCharMask{};
        usize minLen = 0u;
        usize maxLen = 0u;
    };


public:
    using MacroMap = MStringMap<PreprocessorMacro>;
    using IncludedSet = PreprocessorIncludes::IncludedSet;
    using IncludedList = PreprocessorIncludes::IncludedList;
    using IncludedRangeList = PreprocessorIncludes::IncludedRangeList;


public:
    [[nodiscard]] static usize AppendPreprocessorNumber(MStringView text, usize index, b8 allowSignedExponent, MString& out);
    [[nodiscard]] static b8 TryParseRawStringOpening(MStringView text, usize quoteIndex, MStringView& outDelimiter)noexcept;
    [[nodiscard]] static b8 FindRawStringClosing(MStringView text, usize searchStart, MStringView delimiter, usize& outAfterCloseQuote)noexcept;


public:
    [[nodiscard]] static constexpr b8 TrySplitObjectMacroDefinition(const MStringView definition, MStringView& outName, MStringView& outBody)noexcept{
        if(definition.empty())
            return false;
        const usize eqPos = definition.find('=');
        if(eqPos != MStringView::npos){
            outName = definition.substr(0u, eqPos);
            outBody = definition.substr(eqPos + 1u);
            return !outName.empty();
        }
        outName = definition;
        outBody = PreprocessorSemantics::s_DefaultDefinedMacroBody;
        return true;
    }


public:
    Preprocessor(MetaArena& arena, Alloc::ScratchArena& scratchArena, MVector<ParseError>& errors, IIncludeResolver* includeResolver = nullptr, b8 allowNwbInclude = true);


public:
    void defineObjectMacro(MStringView name, MStringView body);

    inline void defineObjectMacros(const Span<const MString> definitions){
        for(const MString& defText : definitions){
            MStringView name;
            MStringView body;
            if(TrySplitObjectMacroDefinition(MStringView(defText.data(), defText.size()), name, body))
                defineObjectMacro(name, body);
        }
    }
    void undefineMacro(MStringView name)noexcept;
    void setMetadataScanMode(const b8 enabled)noexcept{ m_metadataScanMode = enabled; }
    void setIncludeScanMode(const b8 enabled)noexcept{ m_includeScanMode = enabled; }
    [[nodiscard]] b8 isIncludeScanMode()const noexcept{ return m_includeScanMode; }
    [[nodiscard]] b8 isOffsetInIncludedRange(usize offset)const noexcept;
    [[nodiscard]] MStringView includedFileAtOffset(usize offset)const noexcept{ return m_includes.includedFileAtOffset(offset); }
    [[nodiscard]] u32 includedFileIndexAtOffset(usize offset)const noexcept{ return m_includes.includedFileIndexAtOffset(offset); }
    [[nodiscard]] MStringView topLevelIncludedFileAtOffset(usize offset)const noexcept{ return m_includes.topLevelIncludedFileAtOffset(offset); }
    [[nodiscard]] MStringView resolveIncludedNamespaceAtOffset(usize offset)const noexcept;

    [[nodiscard]] b8 process(MStringView source, MString& outProcessed);
    [[nodiscard]] b8 includeAdditionalModule(MStringView modulePath, MString& outProcessed, MString& outResolvedKey, b8& outFreshlyLoaded);
    void notifyMacroReferenced(const PreprocessorMacro& macro);

    [[nodiscard]] Span<const MString> includedFiles()const noexcept{ return m_includes.includedFiles(); }
    [[nodiscard]] Span<const MString> includedFileResolvedKeys()const noexcept{ return m_includes.includedFileResolvedKeys(); }
    [[nodiscard]] MStringView includeSpelling(const usize index)const noexcept{ return m_includes.includeSpelling(index); }
    [[nodiscard]] Span<const MString> resolvedIncludedFiles()const noexcept{ return m_includes.resolvedIncludedFiles(); }
    [[nodiscard]] Span<const MString> includeParents(MStringView resolvedKey)const noexcept{ return m_includes.includeParents(resolvedKey); }
    [[nodiscard]] Span<const MString> macroDefiningFiles()const noexcept{ return {m_macroDefiningFiles.data(), m_macroDefiningFiles.size()}; }
    [[nodiscard]] Span<const MString> macroCustomizedFiles()const noexcept{ return {m_macroCustomizedFiles.data(), m_macroCustomizedFiles.size()}; }


private:
    void rebuildMacroFilter()noexcept;
    void recordMacroDefiningFile(MStringView currentFileKey);
    void recordMacroCustomizedFile(MStringView fileKey);
    [[nodiscard]] b8 processInternal(MStringView source, u32 depth, MStringView currentFileKey, MString& outProcessed);
    [[nodiscard]] b8 handleDirective(MStringView directiveLine, u32 line, u32 depth, MStringView currentFileKey, Vector<ConditionalFrame, Alloc::ScratchArena>& condStack, MString& outProcessed);
    [[nodiscard]] b8 handleDefine(MStringView rest, u32 line);
    [[nodiscard]] b8 handleUndef(MStringView rest, u32 line);
    [[nodiscard]] b8 evaluateCondition(MStringView exprText, u32 line, b8& outResult);


private:
    MetaArena& m_arena;
    Alloc::ScratchArena& m_scratchArena;
    MVector<ParseError>& m_errors;
    MacroMap m_macros;
    MacroFilter m_macroFilter;
    PreprocessorIncludes m_includes;
    MStringMap<u8> m_macroDefiningFileSet;
    MVector<MString> m_macroDefiningFiles;
    MStringMap<u8> m_macroCustomizedFileSet;
    MVector<MString> m_macroCustomizedFiles;
    MVector<ActiveFileFrame> m_activeFileStack;
    u64 m_macroSeq = 0u;
    u32 m_functionMacroCount = 0u;
    b8 m_metadataScanMode = false;
    b8 m_includeScanMode = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

