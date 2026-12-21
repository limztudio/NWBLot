// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_backend.h"
#include "cpp_portability_checker.h"
#include "header_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CppBackend::Emit(
    MetaArena& arena,
    MString& outHeader,
    MString& outSource,
    MVector<ParseError>& errors,
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    const MStringView namespacePath,
    const MStringView headerFilename,
    const Span<const NamespacePreambleConfig> namespacePreambles,
    const MStringView logicVirtualPath,
    const MStringView subsystemVirtualPath
){
    for(const ClassDecl* cls : unit.classes){
        if(cls && !cls->isImported && !cls->isExtern && cls->isLogic && logicVirtualPath.empty()){
            errors.push_back(ParseError{
                cls->span.line,
                cls->span.column,
                MString("'[logic]' class requires a logic virtual path (configure --logic-root / LOGIC_ROOTS)", arena),
            });
            return false;
        }
        if(cls && !cls->isImported && !cls->isExtern && cls->isSubsystem && subsystemVirtualPath.empty()){
            errors.push_back(ParseError{
                cls->span.line,
                cls->span.column,
                MString("'[subsystem]' class requires '--subsystem-root' matching the input file path", arena),
            });
            return false;
        }
    }

    CppPortabilityChecker portabilityChecker(arena, symbols);
    if(!portabilityChecker.checkTranslationUnit(unit, errors))
        return false;

    HeaderEmitter headerEmitter(arena, symbols, namespacePreambles, logicVirtualPath, subsystemVirtualPath);
    SourceEmitter sourceEmitter(arena, symbols, logicVirtualPath, subsystemVirtualPath);

    outHeader = headerEmitter.emitHeader(unit, namespacePath);
    outSource = sourceEmitter.emitSource(unit, headerFilename, namespacePath);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

