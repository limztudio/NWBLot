// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_backend.h"
#include "cpp_portability_checker.h"
#include "header_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CppBackend::Emit(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    const MStringView namespacePath,
    const MStringView headerFilename,
    MetaArena& arena,
    MString& outHeader,
    MString& outSource,
    MVector<ParseError>& errors,
    const Span<const NamespacePreambleConfig> namespacePreambles,
    const SubsystemCodegenConfig& subsystemConfig
){
    for(const ClassDecl* cls : unit.classes){
        if(cls && !cls->isImported && !cls->isExtern && !cls->subsystemTypeName.empty() && !subsystemConfig.valid()){
            errors.push_back(ParseError{
                cls->span.line,
                cls->span.column,
                MString("'[subsystem(...)]' requires valid subsystem codegen configuration (header, family, descriptor, load, validate)", arena),
            });
            return false;
        }
    }

    CppPortabilityChecker portabilityChecker(arena, symbols);
    if(!portabilityChecker.checkTranslationUnit(unit, errors))
        return false;

    HeaderEmitter headerEmitter(arena, symbols, namespacePreambles, subsystemConfig);
    SourceEmitter sourceEmitter(arena, symbols);

    outHeader = headerEmitter.emitHeader(unit, namespacePath);
    outSource = sourceEmitter.emitSource(unit, headerFilename, namespacePath);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

