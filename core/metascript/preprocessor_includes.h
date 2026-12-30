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
    [[nodiscard]] virtual b8 shouldSkipMissingInclude(MStringView, b8)noexcept{ return false; }
    virtual void popIncludeScope()noexcept{}
    [[nodiscard]] virtual MStringView resolveIncludeNamespace(MStringView)const noexcept{ return {}; }
    [[nodiscard]] virtual MString resolveCanonicalIncludePath(MStringView, MetaArena& arena)const{ return MString(arena); }
    [[nodiscard]] virtual MString resolveSiblingCppHeader(MStringView, MetaArena& arena, MString&)const{ return MString(arena); }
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


public:
    using IncludedSet = MStringMap<b8>;
    using IncludedList = MVector<MString>;
    using IncludedRangeList = MVector<IncludedByteRange>;
    using IncludeParentMap = MStringMap<MVector<MString>>;


public:
    PreprocessorIncludes(MetaArena& arena, MVector<ParseError>& errors, IIncludeResolver* includeResolver, b8 allowNwbInclude);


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
    [[nodiscard]] MStringView includeSpelling(const usize index)const noexcept{ return m_includeSpellings[index]; }
    [[nodiscard]] Span<const MString> resolvedIncludedFiles()const noexcept{ return {m_resolvedIncludedFiles.data(), m_resolvedIncludedFiles.size()}; }
    [[nodiscard]] Span<const MString> includeParents(MStringView resolvedKey)const noexcept;
    [[nodiscard]] b8 process(Preprocessor& owner, MString& outProcessed, MStringView rest, u32 line, u32 depth, MStringView currentFileKey);
    [[nodiscard]] b8 processExternalModule(Preprocessor& owner, MString& outProcessed, MString& outResolvedKey, b8& outFreshlyLoaded, MStringView modulePath);


private:
    void recordIncludeParent(MStringView childKey, MStringView parentKey);
    [[nodiscard]] const IncludedByteRange* findIncludedByteRangeAtOffset(usize offset)const noexcept;


private:
    MetaArena& m_arena;
    MVector<ParseError>& m_errors;
    IIncludeResolver* m_includeResolver = nullptr;
    IncludedSet m_includedSet;
    IncludedList m_includedFiles;
    IncludedList m_includedFileResolvedKeys;
    IncludedList m_resolvedIncludedFiles;
    IncludedList m_includeSpellings;
    IncludeParentMap m_includeParents;
    IncludedRangeList m_includedByteRanges;
    IncludedRangeList m_topLevelByteRanges;
    b8 m_allowNwbInclude = true;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

