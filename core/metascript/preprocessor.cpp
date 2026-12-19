// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "preprocessor.h"
#include "preprocessor_macro_expander.h"
#include "preprocessor_semantics.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_metascript_preprocessor{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


constexpr u32 s_MaxIncludeDepth = 64u;

[[nodiscard]] b8 ParseSingleMacroDirectiveName(
    const MStringView rest,
    const u32 line,
    const MStringView expectedMsg,
    const MStringView trailingMsg,
    const b8 rejectDefined,
    MetaArena& arena,
    MVector<ParseError>& errors,
    MStringView& outName
){
    if(rest.empty() || !IsAsciiIdentifierStart(rest[0])){
        errors.push_back(ParseError{line, 1u, MString(expectedMsg.data(), expectedMsg.size(), arena)});
        return false;
    }
    outName = ExtractLeadingIdentifier(rest);
    if(rejectDefined && outName == PreprocessorSemantics::s_DefinedOperator){
        errors.push_back(ParseError{line, 1u, MString("'defined' cannot be undefined", arena)});
        return false;
    }
    if(!TrimView(rest.substr(outName.size())).empty()){
        errors.push_back(ParseError{line, 1u, MString(trailingMsg.data(), trailingMsg.size(), arena)});
        return false;
    }
    return true;
}

[[nodiscard]] MStringView StripLineComment(const MStringView line, MString& outRewritten)noexcept{
    b8 inString = false;
    b8 inChar = false;
    for(usize i = 0u; i < line.size(); ++i){
        if(!inString && !inChar && line[i] == '"'){
            usize afterClose = 0u;
            b8 unterminated = false;
            if(PreprocessorSemantics::TrySkipRawStringLiteral(line, i, afterClose, unterminated)){
                if(unterminated)
                    return line;
                i = afterClose - 1u;
                continue;
            }
        }
        if(!inChar && line[i] == '"' && !IsEscapedQuoteAt(line, i))
            inString = !inString;
        else if(!inString && line[i] == '\'' && !IsEscapedQuoteAt(line, i))
            inChar = !inChar;
        if(!inString && !inChar && i + 1u < line.size() && line[i] == '/' && line[i + 1u] == '/')
            return line.substr(0u, i);
        if(!inString && !inChar && line[i] == '/' && line.substr(i).starts_with(PreprocessorSemantics::s_BlockCommentOpen)){
            const usize endComment = line.find(PreprocessorSemantics::s_BlockCommentClose, i + PreprocessorSemantics::s_BlockCommentOpen.size());
            if(endComment == MStringView::npos || TrimView(line.substr(endComment + PreprocessorSemantics::s_BlockCommentClose.size())).empty())
                return line.substr(0u, i);
            MString tailRewritten(outRewritten.get_allocator());
            const MStringView tail = StripLineComment(line.substr(endComment + PreprocessorSemantics::s_BlockCommentClose.size()), tailRewritten);
            outRewritten.clear();
            outRewritten.reserve(i + 1u + tail.size());
            outRewritten.append(line.data(), i);
            outRewritten.push_back(' ');
            outRewritten.append(tail.data(), tail.size());
            return MStringView(outRewritten.data(), outRewritten.size());
        }
    }
    return line;
}

struct MacroCallScanState{
    usize scanOffset = 0u;
    u32 parenDepth = 0u;
};

[[nodiscard]] b8 HasUnclosedFunctionMacroCall(const MStringView text, const Preprocessor::MacroMap& macros, MacroCallScanState& state)noexcept{
    const auto scanToMatchingParen = [&](usize scan, u32 parenDepth, usize& outNextOffset)noexcept -> b8 {
        while(scan < text.size() && parenDepth > 0u){
            const usize stepStart = scan;
            b8 innerTerminator = false;
            if(PreprocessorSemantics::AdvancePreprocessorScanStep(text, 0u, true, scan, innerTerminator)){
                if(innerTerminator){
                    state.scanOffset = stepStart;
                    state.parenDepth = parenDepth;
                    return true;
                }
                continue;
            }
            const MChar ch = text[scan];
            if(ch == '(')
                ++parenDepth;
            else if(ch == ')')
                --parenDepth;
            ++scan;
        }
        if(parenDepth > 0u){
            state.scanOffset = scan;
            state.parenDepth = parenDepth;
            return true;
        }
        outNextOffset = scan;
        return false;
    };

    usize i = state.scanOffset;
    if(state.parenDepth > 0u){
        if(scanToMatchingParen(i, state.parenDepth, i))
            return true;
        state.parenDepth = 0u;
    }

    while(i < text.size()){
        b8 hitTerminator = false;
        if(PreprocessorSemantics::AdvancePreprocessorScanStep(text, 0u, true, i, hitTerminator)){
            if(hitTerminator)
                break;
            continue;
        }
        if(IsAsciiIdentifierStart(text[i])){
            const usize idStart = i;
            while(i < text.size() && IsAsciiIdentifierChar(text[i]))
                ++i;
            const MStringView ident = text.substr(idStart, i - idStart);
            const auto it = macros.find(ident);
            if(it == macros.end() || !it.value().isFunctionLike)
                continue;

            usize lookahead = i;
            while(lookahead < text.size() && (text[lookahead] == ' ' || text[lookahead] == '\t'))
                ++lookahead;
            if(lookahead >= text.size() || text[lookahead] != '(')
                continue;

            if(scanToMatchingParen(lookahead + 1u, 1u, i))
                return true;
            continue;
        }
        ++i;
    }
    state.scanOffset = i;
    state.parenDepth = 0u;
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize Preprocessor::AppendPreprocessorNumber(const MStringView text, const usize index, const b8 allowSignedExponent, MString& out){
    const usize end = PreprocessorSemantics::SkipPreprocessorNumber(text, index, allowSignedExponent);
    if(end > index)
        out.append(text.data() + index, end - index);
    return end;
}

b8 Preprocessor::TryParseRawStringOpening(const MStringView text, const usize quoteIndex, MStringView& outDelimiter)noexcept{
    return PreprocessorSemantics::TryParseRawStringOpening(text, quoteIndex, outDelimiter);
}

b8 Preprocessor::FindRawStringClosing(const MStringView text, const usize searchStart, const MStringView delimiter, usize& outAfterCloseQuote)noexcept{
    return PreprocessorSemantics::FindRawStringClosing(text, searchStart, delimiter, outAfterCloseQuote);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Preprocessor::Preprocessor(MetaArena& arena, Alloc::ScratchArena& scratchArena, MVector<ParseError>& errors, IIncludeResolver* includeResolver, const b8 allowNwbInclude)
    : m_arena(arena)
    , m_scratchArena(scratchArena)
    , m_errors(errors)
    , m_macros(0, TransparentStringHash<MString>(), TransparentStringEqual<MString>(), arena)
    , m_includes(arena, errors, includeResolver, allowNwbInclude)
    , m_macroDefiningFileSet(0, TransparentStringHash<MString>(), TransparentStringEqual<MString>(), arena)
    , m_macroDefiningFiles(arena)
    , m_macroCustomizedFileSet(0, TransparentStringHash<MString>(), TransparentStringEqual<MString>(), arena)
    , m_macroCustomizedFiles(arena)
    , m_activeFileStack(arena)
{
#if defined(NWB_DEBUG) && NWB_DEBUG
    defineObjectMacro(PreprocessorSemantics::s_DebugConfigMacro, PreprocessorSemantics::s_DefaultDefinedMacroBody);
#endif
#if defined(NWB_OPTIMIZE) && NWB_OPTIMIZE
    defineObjectMacro(PreprocessorSemantics::s_OptimizeConfigMacro, PreprocessorSemantics::s_DefaultDefinedMacroBody);
#endif
#if defined(NWB_FINAL) && NWB_FINAL
    defineObjectMacro(PreprocessorSemantics::s_FinalConfigMacro, PreprocessorSemantics::s_DefaultDefinedMacroBody);
#endif
}

void Preprocessor::defineObjectMacro(const MStringView name, const MStringView body){
    if(const auto existing = m_macros.find(name); existing != m_macros.end() && existing.value().isFunctionLike && m_functionMacroCount > 0u)
        --m_functionMacroCount;
    PreprocessorMacro macro(m_arena);
    macro.name.assign(name.data(), name.size());
    macro.body.assign(body.data(), body.size());
    macro.isFunctionLike = false;
    MString key(name.data(), name.size(), m_arena);
    m_macros.insert_or_assign(Move(key), Move(macro));
    rebuildMacroFilter();
}

void Preprocessor::undefineMacro(const MStringView name)noexcept{
    const auto it = m_macros.find(name);
    if(it != m_macros.end()){
        if(it.value().isFunctionLike && m_functionMacroCount > 0u)
            --m_functionMacroCount;
        m_macros.erase(it);
        rebuildMacroFilter();
    }
}

b8 Preprocessor::isOffsetInIncludedRange(const usize offset)const noexcept{
    return m_includes.containsOffset(offset);
}

MStringView Preprocessor::resolveIncludedNamespaceAtOffset(const usize offset)const noexcept{
    return m_includes.resolveNamespaceAtOffset(offset);
}

b8 Preprocessor::process(const MStringView source, MString& outProcessed){
    outProcessed.clear();
    outProcessed.reserve(source.size());
    m_includes.clearRanges();
    return processInternal(source, 0u, PreprocessorSemantics::s_RootFileKey, outProcessed);
}

b8 Preprocessor::includeAdditionalModule(const MStringView modulePath, MString& outProcessed, MString& outResolvedKey, b8& outFreshlyLoaded){
    return m_includes.processExternalModule(*this, outProcessed, outResolvedKey, outFreshlyLoaded, modulePath);
}

void Preprocessor::notifyMacroReferenced(const PreprocessorMacro& macro){
    if(macro.defineSeq == 0u)
        return;
    for(usize i = 1u; i < m_activeFileStack.size(); ++i){
        const ActiveFileFrame& frame = m_activeFileStack[i];
        if(macro.defineSeq <= frame.minOwnMacroSeq)
            recordMacroCustomizedFile(frame.fileKey);
    }
}

void Preprocessor::rebuildMacroFilter()noexcept{
    m_macroFilter.firstCharMask.fill(0u);
    if(m_macros.empty()){
        m_macroFilter.minLen = 0u;
        m_macroFilter.maxLen = 0u;
        return;
    }
    usize minLen = Limit<usize>::s_Max;
    usize maxLen = 0u;
    for(auto it = m_macros.begin(); it != m_macros.end(); ++it){
        const MString& name = it.key();
        if(name.empty())
            continue;
        m_macroFilter.firstCharMask[static_cast<u8>(name[0])] = 1u;
        if(name.size() < minLen)
            minLen = name.size();
        if(name.size() > maxLen)
            maxLen = name.size();
    }
    m_macroFilter.minLen = minLen == Limit<usize>::s_Max ? 0u : minLen;
    m_macroFilter.maxLen = maxLen;
}

void Preprocessor::recordMacroDefiningFile(const MStringView currentFileKey){
    if(currentFileKey.empty() || currentFileKey == PreprocessorSemantics::s_RootFileKey)
        return;
    if(m_macroDefiningFileSet.find(currentFileKey) != m_macroDefiningFileSet.end())
        return;
    m_macroDefiningFileSet.emplace(MString(currentFileKey.data(), currentFileKey.size(), m_arena), 1u);
    m_macroDefiningFiles.emplace_back(currentFileKey.data(), currentFileKey.size(), m_arena);
}

void Preprocessor::recordMacroCustomizedFile(const MStringView fileKey){
    if(fileKey.empty() || fileKey == PreprocessorSemantics::s_RootFileKey)
        return;
    if(m_macroCustomizedFileSet.find(fileKey) != m_macroCustomizedFileSet.end())
        return;
    m_macroCustomizedFileSet.emplace(MString(fileKey.data(), fileKey.size(), m_arena), 1u);
    m_macroCustomizedFiles.emplace_back(fileKey.data(), fileKey.size(), m_arena);
}

b8 Preprocessor::processInternal(const MStringView source, const u32 depth, const MStringView currentFileKey, MString& outProcessed){
    using namespace __hidden_metascript_preprocessor;

    if(depth > s_MaxIncludeDepth){
        m_errors.push_back(ParseError{1u, 1u, MString("maximum #include nesting depth exceeded", m_arena)});
        return false;
    }

    struct ActiveFileStackGuard{
        MVector<ActiveFileFrame>& stack;
        explicit ActiveFileStackGuard(MVector<ActiveFileFrame>& inStack, const MStringView fileKey, const u64 seq)noexcept
            : stack(inStack)
        {
            stack.push_back(ActiveFileFrame{ fileKey, seq });
        }
        ~ActiveFileStackGuard()noexcept{
            if(!stack.empty())
                stack.pop_back();
        }
    };
    const ActiveFileStackGuard activeFileGuard(m_activeFileStack, currentFileKey, m_macroSeq);

    Vector<ConditionalFrame, Alloc::ScratchArena> condStack{m_scratchArena};
    condStack.reserve(8u);

    b8 inBlockComment = false;
    b8 inRawString = false;
    MString rawStringDelimiter(m_arena);
    u32 currentLine = 1u;
    usize pos = 0u;

    const auto updateLineScanState = [&](const MStringView lineToScan, const usize startOffset){
        for(usize scanIdx = startOffset; scanIdx < lineToScan.size();){
            const MChar ch = lineToScan[scanIdx];
            if(ch == '/' && scanIdx + 1u < lineToScan.size() && lineToScan[scanIdx + 1u] == '/')
                break;
            if(ch == '/' && lineToScan.substr(scanIdx).starts_with(PreprocessorSemantics::s_BlockCommentOpen)){
                const usize closeComment = lineToScan.find(PreprocessorSemantics::s_BlockCommentClose, scanIdx + PreprocessorSemantics::s_BlockCommentOpen.size());
                if(closeComment == MStringView::npos){
                    inBlockComment = true;
                    break;
                }
                scanIdx = closeComment + PreprocessorSemantics::s_BlockCommentClose.size();
                continue;
            }
            if(ch == '\'' && scanIdx > startOffset && (IsAsciiDigit(lineToScan[scanIdx - 1u]) || IsAsciiIdentifierChar(lineToScan[scanIdx - 1u]))){
                ++scanIdx;
                continue;
            }
            if(ch == '"'){
                MStringView rawDelim;
                if(TryParseRawStringOpening(lineToScan, scanIdx, rawDelim)){
                    const usize bodyStart = scanIdx + 1u + rawDelim.size() + 1u;
                    usize afterClose = 0u;
                    if(!FindRawStringClosing(lineToScan, bodyStart, rawDelim, afterClose)){
                        inRawString = true;
                        rawStringDelimiter.assign(rawDelim.data(), rawDelim.size());
                        break;
                    }
                    scanIdx = afterClose;
                    continue;
                }
            }
            if(ch == '"' || ch == '\''){
                scanIdx = SkipQuotedLiteral(lineToScan, scanIdx);
                continue;
            }
            if(IsAsciiIdentifierStart(ch)){
                while(scanIdx < lineToScan.size() && IsAsciiIdentifierChar(lineToScan[scanIdx]))
                    ++scanIdx;
                continue;
            }
            ++scanIdx;
        }
    };

    const auto readTrimmedLineAt = [&](const usize start, usize& outLineEnd)noexcept -> MStringView{
        outLineEnd = start;
        while(outLineEnd < source.size() && source[outLineEnd] != '\n')
            ++outLineEnd;
        MStringView line = source.substr(start, outLineEnd - start);
        if(!line.empty() && line.back() == '\r')
            line.remove_suffix(1u);
        return line;
    };

    MString joinedBuffer(m_arena);
    MString rewrittenSegment(m_arena);
    MString expandedTail(m_arena);
    MString expandedLine(m_arena);

    while(pos < source.size()){
        usize lineEnd = pos;
        MStringView rawLine = readTrimmedLineAt(pos, lineEnd);

        const b8 isActive = condStack.empty() || condStack.back().currentActive;
        const u32 startLine = currentLine;
        u32 joinedLines = 0u;

        joinedBuffer.clear();
        if(!inBlockComment && !inRawString){
            b8 hasBackslashCont = !rawLine.empty() && rawLine.back() == '\\';
            const MStringView initialTrimmed = TrimView(rawLine);
            const b8 isDirectiveLine = !initialTrimmed.empty() && initialTrimmed[0] == '#';
            MacroCallScanState macroScanState{};
            b8 hasUnclosedMacro = m_functionMacroCount > 0u && !hasBackslashCont && !isDirectiveLine && isActive && HasUnclosedFunctionMacroCall(rawLine, m_macros, macroScanState);

            if(hasBackslashCont || hasUnclosedMacro){
                const auto appendJoinedSegment = [&](const MStringView segment, const b8 hasBackslash){
                    if(!joinedBuffer.empty() && joinedBuffer.back() != ' ' && joinedBuffer.back() != '\t')
                        joinedBuffer.push_back(' ');
                    if(hasBackslash){
                        joinedBuffer.append(segment.data(), segment.size() - 1u);
                        return;
                    }
                    rewrittenSegment.clear();
                    const MStringView strippedSegment = StripLineComment(segment, rewrittenSegment);
                    joinedBuffer.append(strippedSegment.data(), strippedSegment.size());
                };

                appendJoinedSegment(rawLine, hasBackslashCont);

                while((hasBackslashCont || hasUnclosedMacro) && lineEnd < source.size()){
                    pos = lineEnd + 1u;
                    ++currentLine;
                    ++joinedLines;
                    const MStringView nextRaw = readTrimmedLineAt(pos, lineEnd);
                    hasBackslashCont = !nextRaw.empty() && nextRaw.back() == '\\';
                    appendJoinedSegment(nextRaw, hasBackslashCont);
                    hasUnclosedMacro = m_functionMacroCount > 0u && !hasBackslashCont && !isDirectiveLine && isActive && HasUnclosedFunctionMacroCall(MStringView(joinedBuffer.data(), joinedBuffer.size()), m_macros, macroScanState);
                }
                rawLine = MStringView(joinedBuffer.data(), joinedBuffer.size());
            }
        }

        MStringView effectiveLine = rawLine;
        MStringView commentPrefix;
        if(inRawString){
            usize afterClose = 0u;
            if(!FindRawStringClosing(rawLine, 0u, MStringView(rawStringDelimiter.data(), rawStringDelimiter.size()), afterClose)){
                if(isActive)
                    outProcessed.append(rawLine.data(), rawLine.size());
                outProcessed.push_back('\n');
                pos = (lineEnd < source.size()) ? (lineEnd + 1u) : lineEnd;
                ++currentLine;
                continue;
            }
            commentPrefix = rawLine.substr(0u, afterClose);
            effectiveLine = rawLine.substr(afterClose);
            inRawString = false;
            rawStringDelimiter.clear();
        }
        else if(inBlockComment){
            const usize closeIdx = rawLine.find(PreprocessorSemantics::s_BlockCommentClose);
            if(closeIdx == MStringView::npos){
                if(isActive)
                    outProcessed.append(rawLine.data(), rawLine.size());
                outProcessed.push_back('\n');
                pos = (lineEnd < source.size()) ? (lineEnd + 1u) : lineEnd;
                ++currentLine;
                continue;
            }
            commentPrefix = rawLine.substr(0u, closeIdx + PreprocessorSemantics::s_BlockCommentClose.size());
            effectiveLine = rawLine.substr(closeIdx + PreprocessorSemantics::s_BlockCommentClose.size());
            inBlockComment = false;
        }

        MStringView directiveCandidate = TrimView(effectiveLine);
        while(directiveCandidate.starts_with(PreprocessorSemantics::s_BlockCommentOpen)){
            const usize closeInlineComment = directiveCandidate.find(PreprocessorSemantics::s_BlockCommentClose, PreprocessorSemantics::s_BlockCommentOpen.size());
            if(closeInlineComment == MStringView::npos)
                break;
            directiveCandidate = TrimView(directiveCandidate.substr(closeInlineComment + PreprocessorSemantics::s_BlockCommentClose.size()));
        }
        const MStringView trimmed = directiveCandidate;

        if(!trimmed.empty() && trimmed[0] == '#'){
            const MStringView afterHash = TrimView(trimmed.substr(1u));
            if(isActive && !commentPrefix.empty())
                outProcessed.append(commentPrefix.data(), commentPrefix.size());
            if(!handleDirective(afterHash, startLine, depth, currentFileKey, condStack, outProcessed))
                return false;
            outProcessed.push_back('\n');
        }
        else if(isActive){
            expandedTail.clear();
            MStringView expandedView = effectiveLine;
            PreprocessorMacroExpander::LineScanOutcome scanOutcome{};
            if(!m_macros.empty()){
                PreprocessorMacroExpander macroExpander(m_arena, m_macros, m_errors, &m_macroFilter);
                macroExpander.setOwner(this);
                if(!macroExpander.expandToView(effectiveLine, startLine, expandedTail, expandedView, &scanOutcome))
                    return false;
            }
            if(commentPrefix.empty()){
                if(!m_macros.empty() && !scanOutcome.replaced){
                    if(scanOutcome.enteredBlockComment)
                        inBlockComment = true;
                    else if(scanOutcome.enteredRawString){
                        inRawString = true;
                        rawStringDelimiter.assign(scanOutcome.rawStringDelimiter.data(), scanOutcome.rawStringDelimiter.size());
                    }
                }
                else{
                    updateLineScanState(expandedView, 0u);
                }
                outProcessed.append(expandedView.data(), expandedView.size());
            }
            else{
                expandedLine.clear();
                expandedLine.append(commentPrefix.data(), commentPrefix.size());
                expandedLine.append(expandedView.data(), expandedView.size());
                if(!m_macros.empty() && !scanOutcome.replaced){
                    if(scanOutcome.enteredBlockComment)
                        inBlockComment = true;
                    else if(scanOutcome.enteredRawString){
                        inRawString = true;
                        rawStringDelimiter.assign(scanOutcome.rawStringDelimiter.data(), scanOutcome.rawStringDelimiter.size());
                    }
                }
                else{
                    updateLineScanState(MStringView(expandedLine.data(), expandedLine.size()), commentPrefix.size());
                }
                outProcessed.append(expandedLine.data(), expandedLine.size());
            }
            outProcessed.push_back('\n');
        }
        else{
            updateLineScanState(effectiveLine, 0u);
            outProcessed.push_back('\n');
        }

        for(u32 extraNl = 0u; extraNl < joinedLines; ++extraNl)
            outProcessed.push_back('\n');

        pos = (lineEnd < source.size()) ? (lineEnd + 1u) : lineEnd;
        ++currentLine;
    }

    if(!condStack.empty()){
        m_errors.push_back(ParseError{condStack.back().line, 1u, MString("unterminated preprocessor conditional (#if/#ifdef/#ifndef without #endif)", m_arena)});
        return false;
    }

    return true;
}

b8 Preprocessor::handleDirective(const MStringView directiveLine, const u32 line, const u32 depth, const MStringView currentFileKey, Vector<ConditionalFrame, Alloc::ScratchArena>& condStack, MString& outProcessed){
    using namespace __hidden_metascript_preprocessor;

    MString rewrittenDirectiveBuf(m_arena);
    const MStringView cleanLine = TrimView(StripLineComment(directiveLine, rewrittenDirectiveBuf));
    usize cmdEnd = 0u;
    while(cmdEnd < cleanLine.size() && IsAsciiIdentifierChar(cleanLine[cmdEnd]))
        ++cmdEnd;

    const MStringView cmd = cleanLine.substr(0u, cmdEnd);
    const MStringView rest = TrimView(cleanLine.substr(cmdEnd));
    const b8 parentActive = condStack.empty() || condStack.back().currentActive;
    const PreprocessorDirectiveKind::Enum kind = PreprocessorSemantics::ParseDirectiveKind(cmd);

    switch(kind){
    case PreprocessorDirectiveKind::If:
    case PreprocessorDirectiveKind::Ifdef:
    case PreprocessorDirectiveKind::Ifndef:{
        ConditionalFrame frame;
        frame.line = line;
        frame.parentActive = parentActive;
        if(!parentActive){
            frame.branchTaken = true;
            frame.currentActive = false;
            condStack.push_back(frame);
            return true;
        }
        b8 condResult = false;
        if(kind == PreprocessorDirectiveKind::If){
            if(!evaluateCondition(rest, line, condResult))
                return false;
        }
        else{
            MStringView macroName;
            if(!__hidden_metascript_preprocessor::ParseSingleMacroDirectiveName(
                rest,
                line,
                MStringView("expected macro name after #ifdef/#ifndef"),
                MStringView("unexpected tokens after macro name in #ifdef/#ifndef"),
                false,
                m_arena,
                m_errors,
                macroName
            ))
                return false;
            const auto macroIt = m_macros.find(macroName);
            const b8 defined = macroIt != m_macros.end();
            if(defined)
                notifyMacroReferenced(macroIt.value());
            condResult = (kind == PreprocessorDirectiveKind::Ifdef) ? defined : !defined;
        }
        frame.currentActive = condResult;
        frame.branchTaken = condResult;
        condStack.push_back(frame);
        return true;
    }

    case PreprocessorDirectiveKind::Elif:{
        if(condStack.empty() || condStack.back().seenElse){
            m_errors.push_back(ParseError{line, 1u, MString("unexpected #elif", m_arena)});
            return false;
        }
        ConditionalFrame& frame = condStack.back();
        if(!frame.parentActive || frame.branchTaken){
            frame.currentActive = false;
            return true;
        }
        b8 condResult = false;
        if(!evaluateCondition(rest, line, condResult))
            return false;
        frame.currentActive = condResult;
        frame.branchTaken = condResult;
        return true;
    }

    case PreprocessorDirectiveKind::Else:{
        if(condStack.empty() || condStack.back().seenElse){
            m_errors.push_back(ParseError{line, 1u, MString("unexpected #else", m_arena)});
            return false;
        }
        ConditionalFrame& frame = condStack.back();
        frame.seenElse = true;
        frame.currentActive = frame.parentActive && !frame.branchTaken;
        frame.branchTaken = true;
        return true;
    }

    case PreprocessorDirectiveKind::Endif:{
        if(condStack.empty()){
            m_errors.push_back(ParseError{line, 1u, MString("unexpected #endif without matching #if", m_arena)});
            return false;
        }
        condStack.pop_back();
        return true;
    }

    default:
        break;
    }

    if(!parentActive)
        return true;

    if(kind == PreprocessorDirectiveKind::Define){
        if(!handleDefine(rest, line))
            return false;
        recordMacroDefiningFile(currentFileKey);
        return true;
    }
    if(kind == PreprocessorDirectiveKind::Undef){
        if(!handleUndef(rest, line))
            return false;
        recordMacroDefiningFile(currentFileKey);
        return true;
    }
    if(kind == PreprocessorDirectiveKind::Include){
        if(m_metadataScanMode)
            return true;
        return m_includes.process(*this, outProcessed, rest, line, depth, currentFileKey);
    }
    if(kind == PreprocessorDirectiveKind::Error){
        if(m_metadataScanMode || m_includeScanMode)
            return true;
        const MStringView message = rest.empty() ? MStringView("#error") : rest;
        m_errors.push_back(ParseError{line, 1u, MString(message.data(), message.size(), m_arena)});
        return false;
    }

    if(m_metadataScanMode || m_includeScanMode)
        return true;

    m_errors.push_back(ParseError{line, 1u, MString("unknown preprocessor directive", m_arena)});
    return false;
}

b8 Preprocessor::handleDefine(const MStringView rest, const u32 line){
    using namespace __hidden_metascript_preprocessor;

    if(rest.empty() || !IsAsciiIdentifierStart(rest[0])){
        m_errors.push_back(ParseError{line, 1u, MString("expected macro name after #define", m_arena)});
        return false;
    }

    const MStringView name = ExtractLeadingIdentifier(rest);
    if(name == PreprocessorSemantics::s_DefinedOperator){
        m_errors.push_back(ParseError{line, 1u, MString("'defined' cannot be used as a macro name", m_arena)});
        return false;
    }
    const usize nameEnd = name.size();
    PreprocessorMacro macro(m_arena);
    macro.name.assign(name.data(), name.size());

    if(nameEnd < rest.size() && rest[nameEnd] == '('){
        macro.isFunctionLike = true;
        const usize closeParen = rest.find(')', nameEnd + 1u);
        if(closeParen == MStringView::npos){
            m_errors.push_back(ParseError{line, 1u, MString("unterminated parameter list in function-like #define", m_arena)});
            return false;
        }
        const MStringView paramList = TrimView(rest.substr(nameEnd + 1u, closeParen - (nameEnd + 1u)));
        if(!paramList.empty()){
            usize pStart = 0u;
            for(;;){
                usize comma = paramList.find(',', pStart);
                const b8 hasComma = (comma != MStringView::npos);
                if(!hasComma)
                    comma = paramList.size();
                const MStringView paramName = TrimView(paramList.substr(pStart, comma - pStart));
                if(paramName == PreprocessorSemantics::s_VariadicEllipsis && !hasComma){
                    macro.isVariadic = true;
                    break;
                }
                b8 validParam = IsAsciiIdentifier(paramName);
                for(usize existingIdx = 0u; validParam && existingIdx < macro.parameters.size(); ++existingIdx){
                    if(MStringView(macro.parameters[existingIdx].data(), macro.parameters[existingIdx].size()) == paramName)
                        validParam = false;
                }
                if(!validParam){
                    m_errors.push_back(ParseError{line, 1u, MString("invalid parameter name in function-like #define", m_arena)});
                    return false;
                }
                macro.parameters.push_back(MString(paramName.data(), paramName.size(), m_arena));
                if(!hasComma)
                    break;
                pStart = comma + 1u;
            }
        }
        const MStringView body = TrimView(rest.substr(closeParen + 1u));
        macro.body.assign(body.data(), body.size());
    }
    else{
        const MStringView body = TrimView(rest.substr(nameEnd));
        macro.body.assign(body.data(), body.size());
    }

    if(const auto existing = m_macros.find(name); existing != m_macros.end() && existing.value().isFunctionLike && m_functionMacroCount > 0u)
        --m_functionMacroCount;
    if(macro.isFunctionLike)
        ++m_functionMacroCount;
    macro.defineSeq = ++m_macroSeq;
    MString key(name.data(), name.size(), m_arena);
    m_macros.insert_or_assign(Move(key), Move(macro));
    rebuildMacroFilter();
    return true;
}

b8 Preprocessor::handleUndef(const MStringView rest, const u32 line){
    MStringView name;
    if(!__hidden_metascript_preprocessor::ParseSingleMacroDirectiveName(
        rest,
        line,
        MStringView("expected macro name after #undef"),
        MStringView("unexpected tokens after macro name in #undef"),
        true,
        m_arena,
        m_errors,
        name
    ))
        return false;
    undefineMacro(name);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

