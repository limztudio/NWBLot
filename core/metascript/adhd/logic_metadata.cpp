// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic_metadata.h"

#include "compiler.h"
#include "logic_field_utils.h"
#include "sema/const_eval.h"
#include "tracking_include_resolver.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LogicMetadataExtractor::ExtractFromFile(
    const ::Path<MetaArena>& filePath,
    const Span<const ::Path<MetaArena>> includeDirectories,
    MetaArena& arena,
    ExtractedLogicClassMetadata& outMetadata,
    MVector<MString>& outIncludedPaths,
    MVector<ParseError>& outErrors
){
    outMetadata.logicTypeName.clear();
    outMetadata.className.clear();
    outMetadata.fields.clear();
    outIncludedPaths.clear();
    outErrors.clear();

    return CompileScriptFileForMetadata(
        filePath,
        includeDirectories,
        arena,
        "logic script file does not exist",
        "failed to read logic script file",
        outIncludedPaths,
        outErrors,
        [&](const MStringView sourceText, const MStringView genericFilePath, IIncludeResolver* const resolver){
            return ExtractFromSource(sourceText, genericFilePath, resolver, arena, outMetadata, outErrors);
        }
    );
}

b8 LogicMetadataExtractor::ExtractFromSource(
    const MStringView source,
    const MStringView virtualFilePath,
    IIncludeResolver* const includeResolver,
    MetaArena& arena,
    ExtractedLogicClassMetadata& outMetadata,
    MVector<ParseError>& outErrors
){
    outMetadata.logicTypeName.clear();
    outMetadata.className.clear();
    outMetadata.fields.clear();
    outErrors.clear();

    CompileResult result(arena);
    const ClassDecl* logicClass = nullptr;
    if(!CompileScriptSourceForMetadata(
        source,
        virtualFilePath,
        includeResolver,
        arena,
        "failed to compile logic script metadata",
        "at most one '[logic]' class is allowed per .adhd file",
        "logic script must declare exactly one '[logic]' class",
        result,
        logicClass,
        outErrors,
        [](const ClassDecl& cls)noexcept{ return cls.isLogic; }
    ))
        return false;

    outMetadata.logicTypeName.assign(logicClass->logicTypeName.data(), logicClass->logicTypeName.size());
    outMetadata.className.assign(logicClass->name.data(), logicClass->name.size());
    for(const FieldDecl* field : logicClass->orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        if(field->name == "enabled"){
            ReportAdhdDiagnosticClamped(arena, outErrors, field->span, "'[logic]' class cannot declare a reflected field named 'enabled' (reserved for logic component enabled state)");
            return false;
        }
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, result.symbols, info)){
            ReportAdhdDiagnosticClamped(arena, outErrors, field->span, "unsupported reflected field type on '[logic]' class");
            return false;
        }

        LogicFieldMetadata& outField = outMetadata.fields.emplace_back(arena);
        outField.name.assign(field->name.data(), field->name.size());
        outField.kind = info.kind;
        outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        if(info.kind == LogicMetadataFieldKind::EnumValue && info.enumDecl){
            if(!ExtractReflectedEnumEntries(
                *info.enumDecl,
                result.symbols,
                arena,
                "failed to evaluate enum entry value on '[logic]' field",
                outField.enumEntries,
                outErrors
            ))
                return false;
        }
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
