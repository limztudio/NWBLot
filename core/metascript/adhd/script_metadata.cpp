// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "script_metadata.h"

#include "bridge_utils.h"
#include "compiler.h"
#include "logic_field_utils.h"
#include "sema/const_eval.h"

#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_script_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ExtractReflectedEnumEntries(
    const EnumDecl& enumDecl,
    const SymbolTable& symbols,
    MetaArena& arena,
    const MStringView evalError,
    MVector<ScriptEnumEntryMetadata>& outEntries,
    MVector<ParseError>& outErrors
){
    i64 nextValue = 0;
    for(const EnumEntry& entry : enumDecl.entries){
        if(entry.valueExpr){
            i64 evaluated = 0;
            if(!TryEvaluateExprConstant(entry.valueExpr, symbols, 0u, &enumDecl, evaluated)){
                ReportAdhdDiagnosticClamped(arena, outErrors, entry.span, evalError);
                return false;
            }
            nextValue = evaluated;
        }
        if(IsEnumEntryReflected(entry)){
            ScriptEnumEntryMetadata& outEntry = outEntries.emplace_back(arena);
            outEntry.name.assign(entry.name.data(), entry.name.size());
            outEntry.value = nextValue;
        }
        nextValue = static_cast<i64>(static_cast<u64>(nextValue) + 1u);
    }
    return true;
}

[[nodiscard]] b8 TryExtractAssetRefString(
    const Expr* expr,
    const SymbolTable& symbols,
    MString& outText,
    const u32 depth = 0u
){
    if(!expr || depth >= 8u)
        return false;

    if(expr->kind == ExprKind::StringLiteral){
        outText.assign(expr->text.data(), expr->text.size());
        return true;
    }

    if(expr->kind == ExprKind::Identifier || expr->kind == ExprKind::ScopeAccess){
        const Stmt* const constStmt = symbols.findGlobalConstantRef(*expr);
        if(constStmt && constStmt->expr)
            return TryExtractAssetRefString(constStmt->expr, symbols, outText, depth + 1u);
        return false;
    }

    if(expr->kind == ExprKind::Call && expr->lhs && expr->arguments.size() == 1u){
        MStringView calleeName;
        if(expr->lhs->kind == ExprKind::Identifier)
            calleeName = symbols.resolveBaseTypeName(expr->lhs->text);
        if(calleeName == "AssetRef" || calleeName == "Name" || calleeName == "StringView")
            return TryExtractAssetRefString(expr->arguments[0], symbols, outText, depth + 1u);
    }

    return false;
}

void ExtractConstructorAssetRefDefaults(
    const ClassDecl& subsystemClass,
    const SymbolTable& symbols,
    MetaArena& arena,
    ExtractedScriptClassMetadata& metadata
){
    const MethodDecl* defaultCtor = nullptr;
    for(const MethodDecl* method : subsystemClass.methods){
        if(method && method->isConstructor && method->params.empty() && method->hasBody){
            defaultCtor = method;
            break;
        }
    }
    if(!defaultCtor)
        return;

    MString extracted(arena);
    for(const Stmt* stmt : defaultCtor->body){
        if(!stmt || stmt->kind != StmtKind::ExprStmt || !stmt->expr)
            continue;
        const Expr* const expr = stmt->expr;

        if(expr->kind == ExprKind::Binary && expr->op == TokenType::Equal && expr->lhs && expr->lhs->kind == ExprKind::ThisMember && expr->rhs){
            const usize index = metadata.fieldIndex(expr->lhs->text);
            if(index == metadata.fields.size())
                continue;
            ScriptFieldMetadata& field = metadata.fields[index];
            if(field.kind != ECS::LogicFieldKind::AssetRef)
                continue;
            extracted.clear();
            if(TryExtractAssetRefString(expr->rhs, symbols, extracted))
                field.defaultAssetRef.assign(extracted.data(), extracted.size());
            continue;
        }

        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->lhs && expr->lhs->lhs->kind == ExprKind::ThisMember){
            const usize index = metadata.fieldIndex(expr->lhs->lhs->text);
            if(index == metadata.fields.size())
                continue;
            ScriptFieldMetadata& field = metadata.fields[index];
            if(field.kind != ECS::LogicFieldKind::AssetRefList)
                continue;
            const MStringView methodName = expr->lhs->text;
            if(methodName == "clear" && expr->arguments.empty()){
                field.defaultAssetRefList.clear();
            }
            else if((methodName == "push_back" || methodName == "emplace_back") && expr->arguments.size() == 1u){
                extracted.clear();
                if(TryExtractAssetRefString(expr->arguments[0], symbols, extracted)){
                    MString& item = field.defaultAssetRefList.emplace_back(arena);
                    item.assign(extracted.data(), extracted.size());
                }
            }
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ScriptMetadataExtractor::ExtractFromFile(
    const ScriptMetadataKind::Enum kind,
    const ::Path<MetaArena>& filePath,
    const Span<const ::Path<MetaArena>> includeDirectories,
    MetaArena& arena,
    ExtractedScriptClassMetadata& outMetadata,
    MVector<MString>& outIncludedPaths,
    MVector<ParseError>& outErrors
){
    outMetadata.clear();
    outIncludedPaths.clear();
    outErrors.clear();

    const b8 subsystem = kind == ScriptMetadataKind::Subsystem;
    const auto regular = IsRegularFile(filePath);
    if(!regular || !*regular){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, subsystem ? "subsystem script file does not exist" : "logic script file does not exist");
        return false;
    }
    MString source(arena);
    if(!ReadTextFile(filePath, source)){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, subsystem ? "failed to read subsystem script file" : "failed to read logic script file");
        return false;
    }
    const auto resolved = ResolveComparisonPath(filePath);
    const ::Path<MetaArena>& effectivePath = resolved ? *resolved : filePath;
    const MString genericPath = PathToGenericString<MChar>(arena, effectivePath);
    const MString parent = PathToGenericString<MChar>(arena, effectivePath.parentPath());
    AdhdBridgeIncludeResolver resolver(parent, includeDirectories, arena, genericPath, &outIncludedPaths);
    return ExtractFromSource(kind, source, genericPath, &resolver, arena, outMetadata, outErrors);
}

b8 ScriptMetadataExtractor::ExtractFromSource(
    const ScriptMetadataKind::Enum kind,
    const MStringView source,
    const MStringView virtualFilePath,
    IIncludeResolver* const includeResolver,
    MetaArena& arena,
    ExtractedScriptClassMetadata& outMetadata,
    MVector<ParseError>& outErrors
){
    outMetadata.clear();
    outErrors.clear();
    if(kind != ScriptMetadataKind::Logic && kind != ScriptMetadataKind::Subsystem){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, "invalid script metadata kind");
        return false;
    }

    const b8 subsystem = kind == ScriptMetadataKind::Subsystem;
    CompileResult result(arena);
    Compiler::CompileOptions options;
    options.source = source;
    options.virtualFilePath = virtualFilePath;
    options.includeResolver = includeResolver;
    options.enableAutoProjectCppIncludes = false;
    options.emitCpp = false;
    options.emitSlang = false;
    if(!Compiler::Compile(options, arena, result)){
        outErrors.reserve(result.errors.size());
        for(const ParseError& error : result.errors)
            outErrors.push_back(error);
        if(outErrors.empty())
            ReportAdhdDiagnosticClamped(arena, outErrors, {}, subsystem ? "failed to compile subsystem script metadata" : "failed to compile logic script metadata");
        return false;
    }

    const ClassDecl* script = nullptr;
    for(const ClassDecl* cls : result.unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !(subsystem ? cls->isSubsystem : cls->isLogic))
            continue;
        if(script){
            ReportAdhdDiagnosticClamped(arena, outErrors, cls->span, subsystem ? "at most one '[subsystem]' class is allowed per .adhd file" : "at most one '[logic]' class is allowed per .adhd file");
            return false;
        }
        script = cls;
    }
    if(!script){
        ReportAdhdDiagnosticClamped(arena, outErrors, {}, subsystem ? "subsystem script must declare exactly one '[subsystem]' class" : "logic script must declare exactly one '[logic]' class");
        return false;
    }

    const MStringView typeName = subsystem ? script->subsystemTypeName : script->logicTypeName;
    outMetadata.typeName.assign(typeName.data(), typeName.size());
    outMetadata.className.assign(script->name.data(), script->name.size());
    if(subsystem){
        outMetadata.parentSubsystemTypeNames.reserve(script->subsystemParentTypeNames.size());
        for(const MStringView parentTypeName : script->subsystemParentTypeNames)
            outMetadata.parentSubsystemTypeNames.emplace_back(parentTypeName.data(), parentTypeName.size(), arena);
    }

    for(const FieldDecl* field : script->orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        if(!subsystem && field->name == "enabled"){
            ReportAdhdDiagnosticClamped(arena, outErrors, field->span, "'[logic]' class cannot declare a reflected field named 'enabled' (reserved for logic component enabled state)");
            return false;
        }

        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, result.symbols, info, subsystem)){
            ReportAdhdDiagnosticClamped(arena, outErrors, field->span, subsystem ? "unsupported reflected field type on '[subsystem]' class" : "unsupported reflected field type on '[logic]' class");
            return false;
        }

        ScriptFieldMetadata& outField = outMetadata.fields.emplace_back(arena);
        outField.name.assign(field->name.data(), field->name.size());
        outField.kind = info.kind;
        const b8 assetReference = info.kind == ECS::LogicFieldKind::AssetRef || info.kind == ECS::LogicFieldKind::AssetRefList;
        if(!subsystem || !assetReference || info.hasDeclaredAssetType)
            outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        if(subsystem && info.kind == ECS::LogicFieldKind::AssetRef && field->defaultExpr){
            if(!__hidden_adhd_script_metadata::TryExtractAssetRefString(field->defaultExpr, result.symbols, outField.defaultAssetRef))
                outField.defaultAssetRef.clear();
        }
        else if(info.kind == ECS::LogicFieldKind::EnumValue && info.enumDecl){
            if(!__hidden_adhd_script_metadata::ExtractReflectedEnumEntries(
                *info.enumDecl,
                result.symbols,
                arena,
                subsystem ? "failed to evaluate enum entry value on '[subsystem]' field" : "failed to evaluate enum entry value on '[logic]' field",
                outField.enumEntries,
                outErrors
            ))
                return false;
        }
    }

    if(subsystem)
        __hidden_adhd_script_metadata::ExtractConstructorAssetRefDefaults(*script, result.symbols, arena, outMetadata);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

