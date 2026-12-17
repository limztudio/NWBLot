// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_backend.h"
#include "slang_decl_emitter.h"
#include "slang_portability_checker.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangBackend::CheckPortability(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    SlangPortabilityChecker portabilityChecker(arena, symbols);
    return portabilityChecker.checkTranslationUnit(unit, errors);
}

b8 SlangBackend::Emit(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    const MStringView namespacePath,
    MetaArena& arena,
    MString& outSlang,
    MVector<ParseError>& errors,
    CompiledSlangMetadata* const outMetadata,
    const b8 strictHalfRounding,
    const b8 strictRawBufferBounds
){
    if(!CheckPortability(unit, symbols, arena, errors))
        return false;

    SlangDeclEmitter declEmitter(arena, symbols, strictHalfRounding, strictRawBufferBounds);
    outSlang = declEmitter.emitSlang(unit, namespacePath, outMetadata);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

