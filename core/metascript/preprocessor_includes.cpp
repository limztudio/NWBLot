// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "preprocessor_includes.h"
#include "preprocessor.h"
#include "preprocessor_macro_expander.h"
#include "preprocessor_semantics.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


PreprocessorIncludes::PreprocessorIncludes(MetaArena& arena, MVector<ParseError>& errors, IIncludeResolver* includeResolver, const b8 allowNwbInclude)
    : m_arena(arena)
    , m_errors(errors)
    , m_includeResolver(includeResolver)
    , m_includedSet(0, TransparentStringHash<MString>(), TransparentStringEqual<MString>(), arena)
    , m_includedFiles(arena)
    , m_includedFileResolvedKeys(arena)
    , m_resolvedIncludedFiles(arena)
    , m_includeSpellings(arena)
    , m_includeParents(0, TransparentStringHash<MString>(), TransparentStringEqual<MString>(), arena)
    , m_includedByteRanges(arena)
    , m_topLevelByteRanges(arena)
    , m_allowNwbInclude(allowNwbInclude)
{}


b8 PreprocessorIncludes::containsOffset(const usize offset)const noexcept{
    usize lo = 0u;
    usize hi = m_topLevelByteRanges.size();
    while(lo < hi){
        const usize mid = lo + (hi - lo) / 2u;
        if(m_topLevelByteRanges[mid].endOffset <= offset)
            lo = mid + 1u;
        else
            hi = mid;
    }
    if(lo < m_topLevelByteRanges.size()){
        const IncludedByteRange& range = m_topLevelByteRanges[lo];
        return offset >= range.startOffset && offset < range.endOffset;
    }
    return false;
}

MStringView PreprocessorIncludes::includedFileAtOffset(const usize offset)const noexcept{
    if(const IncludedByteRange* range = findIncludedByteRangeAtOffset(offset))
        return MStringView(m_resolvedIncludedFiles[range->resolvedFileIndex].data(), m_resolvedIncludedFiles[range->resolvedFileIndex].size());
    return {};
}

u32 PreprocessorIncludes::includedFileIndexAtOffset(const usize offset)const noexcept{
    if(const IncludedByteRange* range = findIncludedByteRangeAtOffset(offset))
        return static_cast<u32>(range->resolvedFileIndex + 1u);
    return 0u;
}

MStringView PreprocessorIncludes::topLevelIncludedFileAtOffset(const usize offset)const noexcept{
    usize lo = 0u;
    usize hi = m_topLevelByteRanges.size();
    while(lo < hi){
        const usize mid = lo + (hi - lo) / 2u;
        if(m_topLevelByteRanges[mid].endOffset <= offset)
            lo = mid + 1u;
        else
            hi = mid;
    }
    if(lo < m_topLevelByteRanges.size()){
        const IncludedByteRange& range = m_topLevelByteRanges[lo];
        if(offset >= range.startOffset && offset < range.endOffset && range.topLevelIncludeIndex < m_includedFiles.size())
            return MStringView(m_includedFiles[range.topLevelIncludeIndex].data(), m_includedFiles[range.topLevelIncludeIndex].size());
    }
    return {};
}

MStringView PreprocessorIncludes::resolveNamespaceAtOffset(const usize offset)const noexcept{
    const MStringView fileKey = includedFileAtOffset(offset);
    if(fileKey.empty() || !m_includeResolver)
        return {};
    return m_includeResolver->resolveIncludeNamespace(fileKey);
}


Span<const MString> PreprocessorIncludes::includeParents(const MStringView resolvedKey)const noexcept{
    const auto it = m_includeParents.find(resolvedKey);
    if(it == m_includeParents.end())
        return {};
    return {it.value().data(), it.value().size()};
}

b8 PreprocessorIncludes::process(Preprocessor& owner, MString& outProcessed, const MStringView rest, const u32 line, const u32 depth, const MStringView currentFileKey){
    MString expandedRest(m_arena);
    MStringView effectiveRest = TrimView(rest);
    if(!effectiveRest.empty() && effectiveRest[0] != '"' && effectiveRest[0] != '<' && !owner.m_macros.empty()){
        PreprocessorMacroExpander macroExpander(m_arena, owner.m_macros, m_errors, &owner.m_macroFilter);
        macroExpander.setOwner(&owner);
        if(!macroExpander.expand(effectiveRest, line, expandedRest))
            return false;
        effectiveRest = TrimView(MStringView(expandedRest.data(), expandedRest.size()));
    }

    if(effectiveRest.size() < 3u){
        m_errors.push_back(ParseError{line, 1u, MString("invalid #include syntax", m_arena)});
        return false;
    }

    const MChar openChar = effectiveRest[0];
    const MChar closeChar = (openChar == '"') ? '"' : ((openChar == '<') ? '>' : '\0');
    if(closeChar == '\0'){
        m_errors.push_back(ParseError{line, 1u, MString("expected '\"' or '<' after #include", m_arena)});
        return false;
    }

    const usize closePos = effectiveRest.find(closeChar, 1u);
    if(closePos == MStringView::npos || closePos <= 1u){
        m_errors.push_back(ParseError{line, 1u, MString("unterminated #include path", m_arena)});
        return false;
    }
    if(!TrimView(effectiveRest.substr(closePos + 1u)).empty()){
        m_errors.push_back(ParseError{line, 1u, MString("unexpected tokens after #include path", m_arena)});
        return false;
    }

    const MStringView includePath = effectiveRest.substr(1u, closePos - 1u);
    if(!PreprocessorSemantics::IsAllowedIncludePath(includePath, m_allowNwbInclude)){
        if(owner.isIncludeScanMode())
            return true;
        m_errors.push_back(ParseError{line, 1u, MString("#include may only include '.adhd' or '.nwb' files; bind C++ headers via typed 'extern' declarations and C++ sources", m_arena)});
        return false;
    }
    MString scopedIncludeKey(m_arena);
    scopedIncludeKey.append(currentFileKey.data(), currentFileKey.size());
    scopedIncludeKey.push_back('|');
    scopedIncludeKey.append(includePath.data(), includePath.size());
    if(m_includedSet.find(MStringView(scopedIncludeKey.data(), scopedIncludeKey.size())) != m_includedSet.end())
        return true;
    if(!m_includeResolver){
        m_errors.push_back(ParseError{line, 1u, MString("#include is not available without an include resolver", m_arena)});
        return false;
    }

    MString resolvedKey(m_arena);
    MString content(m_arena);
    if(!m_includeResolver->resolveInclude(includePath, openChar == '<', m_arena, resolvedKey, content)){
        if(m_includeResolver->shouldSkipMissingInclude(includePath, openChar == '<')){
            m_includedSet.emplace(Move(scopedIncludeKey), true);
            return true;
        }
        m_errors.push_back(ParseError{line, 1u, MString("failed to resolve #include file", m_arena)});
        return false;
    }

    m_includedSet.emplace(Move(scopedIncludeKey), true);

    usize topIncludeIndex = m_includedFiles.size();
    if(depth == 0u){
        b8 alreadyListed = false;
        for(usize i = 0u; i < m_includedFiles.size(); ++i){
            if(MStringView(m_includedFiles[i].data(), m_includedFiles[i].size()) == includePath){
                alreadyListed = true;
                topIncludeIndex = i;
                break;
            }
        }
        if(!alreadyListed){
            m_includedFiles.push_back(MString(includePath.data(), includePath.size(), m_arena));
            m_includedFileResolvedKeys.push_back(MString(resolvedKey.data(), resolvedKey.size(), m_arena));
        }
    }
    recordIncludeParent(MStringView(resolvedKey.data(), resolvedKey.size()), currentFileKey);
    if(m_includedSet.find(resolvedKey) != m_includedSet.end()){
        m_includeResolver->popIncludeScope();
        return true;
    }

    m_includedSet.emplace(MString(resolvedKey.data(), resolvedKey.size(), m_arena), true);
    const usize fileIndex = m_resolvedIncludedFiles.size();
    m_resolvedIncludedFiles.push_back(MString(resolvedKey.data(), resolvedKey.size(), m_arena));
    m_includeSpellings.emplace_back(includePath.data(), includePath.size(), m_arena);

    const usize startOffset = outProcessed.size();
    outProcessed.append(s_IncludePushMarker.data(), s_IncludePushMarker.size());
    const b8 ok = owner.processInternal(content, depth + 1u, MStringView(resolvedKey.data(), resolvedKey.size()), outProcessed);
    outProcessed.append(s_IncludePopMarker.data(), s_IncludePopMarker.size());
    m_includeResolver->popIncludeScope();
    if(!ok)
        return false;
    const IncludedByteRange recordedRange{ startOffset, outProcessed.size(), fileIndex, topIncludeIndex };
    m_includedByteRanges.push_back(recordedRange);
    if(depth == 0u)
        m_topLevelByteRanges.push_back(recordedRange);
    return true;
}

b8 PreprocessorIncludes::processExternalModule(
    Preprocessor& owner,
    MString& outProcessed,
    MString& outResolvedKey,
    b8& outFreshlyLoaded,
    const MStringView modulePath
){
    outResolvedKey.clear();
    outFreshlyLoaded = false;

    const MStringView trimmedPath = TrimView(modulePath);
    if(trimmedPath.empty()){
        m_errors.push_back(ParseError{1u, 1u, MString("external module path must not be empty", m_arena)});
        return false;
    }
    if(!PreprocessorSemantics::IsAllowedIncludePath(trimmedPath, false)){
        m_errors.push_back(ParseError{1u, 1u, MString("external module must be an '.adhd' file", m_arena)});
        return false;
    }
    if(!m_includeResolver){
        m_errors.push_back(ParseError{1u, 1u, MString("external module loading requires an include resolver", m_arena)});
        return false;
    }

    MString resolvedKey(m_arena);
    MString content(m_arena);
    if(!m_includeResolver->resolveInclude(trimmedPath, false, m_arena, resolvedKey, content)){
        m_errors.push_back(ParseError{1u, 1u, MString("failed to resolve external '.adhd' module", m_arena)});
        return false;
    }
    outResolvedKey.assign(resolvedKey.data(), resolvedKey.size());

    recordIncludeParent(MStringView(resolvedKey.data(), resolvedKey.size()), MStringView{});
    if(m_includedSet.find(resolvedKey) != m_includedSet.end()){
        m_includeResolver->popIncludeScope();
        return true;
    }

    outFreshlyLoaded = true;
    usize topIncludeIndex = m_includedFiles.size();
    b8 alreadyListed = false;
    for(usize i = 0u; i < m_includedFiles.size(); ++i){
        if(MStringView(m_includedFiles[i].data(), m_includedFiles[i].size()) == trimmedPath){
            alreadyListed = true;
            topIncludeIndex = i;
            break;
        }
    }
    if(!alreadyListed){
        m_includedFiles.push_back(MString(trimmedPath.data(), trimmedPath.size(), m_arena));
        m_includedFileResolvedKeys.push_back(MString(resolvedKey.data(), resolvedKey.size(), m_arena));
    }

    m_includedSet.emplace(MString(resolvedKey.data(), resolvedKey.size(), m_arena), true);
    const usize fileIndex = m_resolvedIncludedFiles.size();
    m_resolvedIncludedFiles.push_back(MString(resolvedKey.data(), resolvedKey.size(), m_arena));
    m_includeSpellings.emplace_back(trimmedPath.data(), trimmedPath.size(), m_arena);

    if(!outProcessed.empty() && outProcessed.back() != '\n')
        outProcessed.append("\r\n");
    const usize startOffset = outProcessed.size();
    outProcessed.append(s_IncludePushMarker.data(), s_IncludePushMarker.size());
    const b8 ok = owner.processInternal(content, 1u, MStringView(resolvedKey.data(), resolvedKey.size()), outProcessed);
    if(!outProcessed.empty() && outProcessed.back() != '\n')
        outProcessed.append("\r\n");
    outProcessed.append(s_IncludePopMarker.data(), s_IncludePopMarker.size());
    outProcessed.append("\r\n");
    m_includeResolver->popIncludeScope();
    if(!ok)
        return false;

    const IncludedByteRange recordedRange{ startOffset, outProcessed.size(), fileIndex, topIncludeIndex };
    m_includedByteRanges.push_back(recordedRange);
    m_topLevelByteRanges.push_back(recordedRange);
    return true;
}

void PreprocessorIncludes::recordIncludeParent(const MStringView childKey, const MStringView parentKey){
    if(childKey.empty())
        return;
    const MStringView normalizedParent = (parentKey == PreprocessorSemantics::s_RootFileKey) ? MStringView{} : parentKey;
    auto it = m_includeParents.find(childKey);
    if(it == m_includeParents.end()){
        auto [insertedIt, inserted] = m_includeParents.emplace(
            MString(childKey.data(), childKey.size(), m_arena),
            MVector<MString>(m_arena)
        );
        it = insertedIt;
    }
    MVector<MString>& parents = it.value();
    for(const MString& existing : parents){
        if(MStringView(existing.data(), existing.size()) == normalizedParent)
            return;
    }
    parents.emplace_back(normalizedParent.data(), normalizedParent.size(), m_arena);
}

const PreprocessorIncludes::IncludedByteRange* PreprocessorIncludes::findIncludedByteRangeAtOffset(const usize offset)const noexcept{
    usize lo = 0u;
    usize hi = m_includedByteRanges.size();
    while(lo < hi){
        const usize mid = lo + (hi - lo) / 2u;
        if(m_includedByteRanges[mid].endOffset <= offset)
            lo = mid + 1u;
        else
            hi = mid;
    }
    for(usize idx = lo; idx < m_includedByteRanges.size(); ++idx){
        const IncludedByteRange& range = m_includedByteRanges[idx];
        if(offset >= range.startOffset && offset < range.endOffset && range.resolvedFileIndex < m_resolvedIncludedFiles.size())
            return &range;
    }
    return nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

