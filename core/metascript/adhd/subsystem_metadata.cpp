// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "subsystem_metadata.h"

#include "compiler.h"
#include "logic_field_utils.h"
#include "sema/const_eval.h"
#include "tracking_include_resolver.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_subsystem_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

[[nodiscard]] SubsystemFieldMetadata* FindFieldByName(MVector<SubsystemFieldMetadata>& fields, const MStringView name)noexcept{
    for(SubsystemFieldMetadata& field : fields){
        if(MStringView(field.name.data(), field.name.size()) == name)
            return &field;
    }
    return nullptr;
}

void ExtractConstructorAssetRefDefaults(
    const ClassDecl& subsystemClass,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<SubsystemFieldMetadata>& fields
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
            SubsystemFieldMetadata* const field = FindFieldByName(fields, expr->lhs->text);
            if(!field || field->kind != LogicMetadataFieldKind::AssetRef)
                continue;
            extracted.clear();
            if(TryExtractAssetRefString(expr->rhs, symbols, extracted))
                field->defaultAssetRef.assign(extracted.data(), extracted.size());
            continue;
        }

        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->lhs && expr->lhs->lhs->kind == ExprKind::ThisMember){
            SubsystemFieldMetadata* const field = FindFieldByName(fields, expr->lhs->lhs->text);
            if(!field || field->kind != LogicMetadataFieldKind::AssetRefList)
                continue;
            const MStringView methodName = expr->lhs->text;
            if(methodName == "clear" && expr->arguments.empty()){
                field->defaultAssetRefList.clear();
            }
            else if((methodName == "push_back" || methodName == "emplace_back") && expr->arguments.size() == 1u){
                extracted.clear();
                if(TryExtractAssetRefString(expr->arguments[0], symbols, extracted)){
                    MString& item = field->defaultAssetRefList.emplace_back(arena);
                    item.assign(extracted.data(), extracted.size());
                }
            }
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SubsystemMetadataExtractor::ExtractFromFile(
    const ::Path<MetaArena>& filePath,
    const Span<const ::Path<MetaArena>> includeDirectories,
    MetaArena& arena,
    ExtractedSubsystemClassMetadata& outMetadata,
    MVector<MString>& outIncludedPaths,
    MVector<ParseError>& outErrors
){
    outMetadata.subsystemTypeName.clear();
    outMetadata.className.clear();
    outMetadata.parentSubsystemTypeNames.clear();
    outMetadata.fields.clear();
    outIncludedPaths.clear();
    outErrors.clear();

    return CompileScriptFileForMetadata(
        filePath,
        includeDirectories,
        arena,
        "subsystem script file does not exist",
        "failed to read subsystem script file",
        outIncludedPaths,
        outErrors,
        [&](const MStringView sourceText, const MStringView genericFilePath, IIncludeResolver* const resolver){
            return ExtractFromSource(sourceText, genericFilePath, resolver, arena, outMetadata, outErrors);
        }
    );
}

b8 SubsystemMetadataExtractor::ExtractFromSource(
    const MStringView source,
    const MStringView virtualFilePath,
    IIncludeResolver* const includeResolver,
    MetaArena& arena,
    ExtractedSubsystemClassMetadata& outMetadata,
    MVector<ParseError>& outErrors
){
    outMetadata.subsystemTypeName.clear();
    outMetadata.className.clear();
    outMetadata.parentSubsystemTypeNames.clear();
    outMetadata.fields.clear();
    outErrors.clear();

    CompileResult result(arena);
    const ClassDecl* subsystemClass = nullptr;
    if(!CompileScriptSourceForMetadata(
        source,
        virtualFilePath,
        includeResolver,
        arena,
        "failed to compile subsystem script metadata",
        "at most one '[subsystem]' class is allowed per .adhd file",
        "subsystem script must declare exactly one '[subsystem]' class",
        result,
        subsystemClass,
        outErrors,
        [](const ClassDecl& cls)noexcept{ return cls.isSubsystem; }
    ))
        return false;

    outMetadata.subsystemTypeName.assign(subsystemClass->subsystemTypeName.data(), subsystemClass->subsystemTypeName.size());
    outMetadata.className.assign(subsystemClass->name.data(), subsystemClass->name.size());
    outMetadata.parentSubsystemTypeNames.reserve(subsystemClass->subsystemParentTypeNames.size());
    for(const MStringView parentTypeName : subsystemClass->subsystemParentTypeNames){
        MString& outParent = outMetadata.parentSubsystemTypeNames.emplace_back(arena);
        outParent.assign(parentTypeName.data(), parentTypeName.size());
    }

    for(const FieldDecl* field : subsystemClass->orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, result.symbols, info, true)){
            ReportAdhdDiagnosticClamped(arena, outErrors, field->span, "unsupported reflected field type on '[subsystem]' class");
            return false;
        }

        SubsystemFieldMetadata& outField = outMetadata.fields.emplace_back(arena);
        outField.name.assign(field->name.data(), field->name.size());
        outField.kind = info.kind;
        if(info.kind != LogicMetadataFieldKind::AssetRef && info.kind != LogicMetadataFieldKind::AssetRefList)
            outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        else if(info.hasDeclaredAssetType)
            outField.auxTypeName.assign(info.auxTypeName.data(), info.auxTypeName.size());
        if(info.kind == LogicMetadataFieldKind::AssetRef && field->defaultExpr){
            MString defaultText(arena);
            if(__hidden_adhd_subsystem_metadata::TryExtractAssetRefString(field->defaultExpr, result.symbols, defaultText))
                outField.defaultAssetRef.assign(defaultText.data(), defaultText.size());
        }
        else if(info.kind == LogicMetadataFieldKind::EnumValue && info.enumDecl){
            if(!ExtractReflectedEnumEntries(
                *info.enumDecl,
                result.symbols,
                arena,
                "failed to evaluate enum entry value on '[subsystem]' field",
                outField.enumEntries,
                outErrors
            ))
                return false;
        }
    }

    __hidden_adhd_subsystem_metadata::ExtractConstructorAssetRefDefaults(*subsystemClass, result.symbols, arena, outMetadata.fields);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
