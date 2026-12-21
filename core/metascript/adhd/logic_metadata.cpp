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

    const auto regular = IsRegularFile(filePath);
    if(!regular || !*regular){
        PushScriptMetadataError(arena, outErrors, {}, "logic script file does not exist");
        return false;
    }

    MString sourceText(arena);
    if(!ReadTextFile(filePath, sourceText)){
        PushScriptMetadataError(arena, outErrors, {}, "failed to read logic script file");
        return false;
    }

    const auto resolvedFile = ResolveComparisonPath(filePath);
    const ::Path<MetaArena>& effectivePath = resolvedFile ? *resolvedFile : filePath;
    const MString genericFilePath = PathToGenericString<MChar>(arena, effectivePath);
    const MString parentDir = PathToGenericString<MChar>(arena, effectivePath.parentPath());

    TrackingScriptIncludeResolver resolver(
        MStringView(parentDir.data(), parentDir.size()),
        includeDirectories,
        arena,
        MStringView(genericFilePath.data(), genericFilePath.size()),
        outIncludedPaths
    );

    return ExtractFromSource(
        MStringView(sourceText.data(), sourceText.size()),
        MStringView(genericFilePath.data(), genericFilePath.size()),
        &resolver,
        arena,
        outMetadata,
        outErrors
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

    Compiler::CompileOptions options;
    options.source = source;
    options.virtualFilePath = virtualFilePath;
    options.includeResolver = includeResolver;
    options.enableAutoProjectCppIncludes = false;
    options.emitCpp = false;
    options.emitSlang = false;

    CompileResult result(arena);
    if(!Compiler::Compile(options, arena, result)){
        outErrors.reserve(result.errors.size());
        for(const ParseError& err : result.errors)
            outErrors.push_back(err);
        if(outErrors.empty())
            PushScriptMetadataError(arena, outErrors, {}, "failed to compile logic script metadata");
        return false;
    }

    const ClassDecl* logicClass = nullptr;
    for(const ClassDecl* cls : result.unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isLogic)
            continue;
        if(logicClass){
            PushScriptMetadataError(arena, outErrors, cls->span, "at most one '[logic]' class is allowed per .adhd file");
            return false;
        }
        logicClass = cls;
    }

    if(!logicClass){
        PushScriptMetadataError(arena, outErrors, {}, "logic script must declare exactly one '[logic]' class");
        return false;
    }

    outMetadata.logicTypeName.assign(logicClass->logicTypeName.data(), logicClass->logicTypeName.size());
    outMetadata.className.assign(logicClass->name.data(), logicClass->name.size());
    for(const FieldDecl* field : logicClass->orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        if(field->name == "enabled"){
            PushScriptMetadataError(arena, outErrors, field->span, "'[logic]' class cannot declare a reflected field named 'enabled' (reserved for logic component enabled state)");
            return false;
        }
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, result.symbols, info)){
            PushScriptMetadataError(arena, outErrors, field->span, "unsupported reflected field type on '[logic]' class");
            return false;
        }

        LogicFieldMetadata& outField = outMetadata.fields.emplace_back(arena);
        outField.name.assign(field->name.data(), field->name.size());
        outField.kind = info.kind;
        outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        if(info.kind == LogicMetadataFieldKind::EnumValue && info.enumDecl){
            i64 nextValue = 0;
            for(const EnumEntry& entry : info.enumDecl->entries){
                if(entry.valueExpr){
                    i64 evaluated = 0;
                    if(!TryEvaluateExprConstant(entry.valueExpr, result.symbols, 0u, info.enumDecl, evaluated)){
                        PushScriptMetadataError(arena, outErrors, entry.span, "failed to evaluate enum entry value on '[logic]' field");
                        return false;
                    }
                    nextValue = evaluated;
                }
                if(IsEnumEntryReflected(entry)){
                    LogicEnumEntryMetadata& outEntry = outField.enumEntries.emplace_back(arena);
                    outEntry.name.assign(entry.name.data(), entry.name.size());
                    outEntry.value = nextValue;
                }
                ++nextValue;
            }
        }
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
