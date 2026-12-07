// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "parser.h"

#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IIncludeResolver{
    virtual ~IIncludeResolver()noexcept = default;


public:
    [[nodiscard]] virtual b8 resolveInclude(MStringView includePath, b8 isAngleBracket, MetaArena& arena, MString& outResolvedKey, MString& outContent) = 0;
    [[nodiscard]] virtual b8 shouldSkipMissingInclude(MStringView, b8, b8)noexcept{ return false; }
    virtual void popIncludeScope()noexcept{}
    [[nodiscard]] virtual MStringView resolveIncludeNamespace(MStringView)const noexcept{ return {}; }
    [[nodiscard]] virtual MString resolveCanonicalIncludePath(MStringView, MetaArena& arena)const{ return MString(arena); }
};


class Preprocessor;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class PreprocessorIncludes final{
public:
    struct IncludedByteRange{
        usize startOffset = 0u;
        usize endOffset = 0u;
        usize resolvedFileIndex = 0u;
        usize topLevelIncludeIndex = 0u;
    };
    using IncludedSet = MStringMap<b8>;
    using IncludedList = MVector<MString>;
    using IncludedRangeList = MVector<IncludedByteRange>;


public:
    PreprocessorIncludes(MetaArena& arena, MVector<ParseError>& errors, IIncludeResolver* includeResolver, b8 allowNwbInclude, b8 allowShaderFragmentIncludes = false);


public:
    void clearRanges()noexcept{
        m_includedByteRanges.clear();
        m_topLevelByteRanges.clear();
    }
    [[nodiscard]] b8 containsOffset(usize offset)const noexcept;
    [[nodiscard]] MStringView includedFileAtOffset(usize offset)const noexcept;
    [[nodiscard]] u32 includedFileIndexAtOffset(usize offset)const noexcept;
    [[nodiscard]] MStringView topLevelIncludedFileAtOffset(usize offset)const noexcept;
    [[nodiscard]] MStringView resolveNamespaceAtOffset(usize offset)const noexcept;
    [[nodiscard]] Span<const MString> includedFiles()const noexcept{ return {m_includedFiles.data(), m_includedFiles.size()}; }
    [[nodiscard]] Span<const MString> includedFileResolvedKeys()const noexcept{ return {m_includedFileResolvedKeys.data(), m_includedFileResolvedKeys.size()}; }
    [[nodiscard]] Span<const MString> resolvedIncludedFiles()const noexcept{ return {m_resolvedIncludedFiles.data(), m_resolvedIncludedFiles.size()}; }
    [[nodiscard]] Span<const u8> resolvedFileSkippedGeneratedIncludes()const noexcept{ return {m_resolvedFileSkippedGeneratedInclude.data(), m_resolvedFileSkippedGeneratedInclude.size()}; }
    [[nodiscard]] b8 skippedGeneratedInclude()const noexcept{ return m_skippedGeneratedInclude; }
    [[nodiscard]] b8 mainFileSkippedGeneratedInclude()const noexcept{ return m_mainFileSkippedGeneratedInclude; }
    [[nodiscard]] b8 process(Preprocessor& owner, MStringView rest, u32 line, u32 depth, MStringView currentFileKey, MString& outProcessed, b8 isGeneratedInclude = false);


private:
    [[nodiscard]] const IncludedByteRange* findIncludedByteRangeAtOffset(usize offset)const noexcept;

private:
    MetaArena& m_arena;
    MVector<ParseError>& m_errors;
    IIncludeResolver* m_includeResolver = nullptr;
    IncludedSet m_includedSet;
    IncludedList m_includedFiles;
    IncludedList m_includedFileResolvedKeys;
    IncludedList m_resolvedIncludedFiles;
    MVector<u8> m_resolvedFileSkippedGeneratedInclude;
    MVector<usize> m_activeResolvedFileStack;
    IncludedRangeList m_includedByteRanges;
    IncludedRangeList m_topLevelByteRanges;
    b8 m_allowNwbInclude = true;
    b8 m_allowShaderFragmentIncludes = false;
    b8 m_skippedGeneratedInclude = false;
    b8 m_mainFileSkippedGeneratedInclude = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

