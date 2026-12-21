// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "class_metadata.h"

#include "parser/decl_parser.h"
#include "../arena_names.h"
#include "../preprocessor.h"

#include <global/source_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_class_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] MStringView StripScopePrefix(const MStringView name)noexcept{
    const usize pos = name.rfind("::");
    return (pos == MStringView::npos) ? name : name.substr(pos + 2u);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ClassMetadataExtractor::ExtractFromSource(
    const MStringView sourceText,
    MetaArena& arena,
    MVector<ExtractedClassMetadata>& outClasses,
    MVector<ParseError>& outErrors,
    const ClassMetadataOptions& options
){
    outClasses.clear();

    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    Preprocessor preprocessor(arena, scratchArena, outErrors, options.includeResolver, false);
    preprocessor.setMetadataScanMode(options.includeResolver == nullptr);
    MString cleanSource(arena);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return false;

    const MStringView cleanView(cleanSource.data(), cleanSource.size());
    TranslationUnit unit(arena);
    ParserCursor cursor(arena, scratchArena, outErrors, cleanView, &preprocessor);
    DeclParser parser(cursor, cleanView, &preprocessor);
    if(!parser.parseTranslationUnit(unit, options.includeResolver))
        return false;

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern || cls->isImported || !cls->templateParams.empty())
            continue;
        ExtractedClassMetadata& dst = outClasses.emplace_back(arena);
        dst.name.assign(cls->name.data(), cls->name.size());
        dst.implementedInterfaces.reserve(cls->implementedInterfaces.size());
        for(const TypeRef* base : cls->implementedInterfaces){
            if(!base || base->name.empty())
                continue;
            const MStringView leaf = __hidden_adhd_class_metadata::StripScopePrefix(base->name);
            dst.implementedInterfaces.emplace_back(leaf.data(), leaf.size(), arena);
        }
        dst.customAttributes.reserve(cls->customAttributes.size());
        for(const CustomAttribute& attr : cls->customAttributes){
            ExtractedCustomAttribute& dstAttr = dst.customAttributes.emplace_back(arena);
            dstAttr.name.assign(attr.name.data(), attr.name.size());
            dstAttr.arguments.reserve(attr.arguments.size());
            for(const CustomAttributeArg& arg : attr.arguments){
                ExtractedCustomAttributeArg& dstArg = dstAttr.arguments.emplace_back(arena);
                dstArg.name.assign(arg.paramName.data(), arg.paramName.size());
                dstArg.value.assign(arg.value.data(), arg.value.size());
                dstArg.kind = arg.kind;
            }
        }
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
