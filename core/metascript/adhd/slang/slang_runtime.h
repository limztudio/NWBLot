// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"

#include <3rd_parties/slang/nwb_global_session.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangApi{
    [[nodiscard]] static const char* GetDeclarationName(slang::DeclReflection* declaration)noexcept{
        return declaration ? ::spReflectionDecl_getName(reinterpret_cast<SlangReflectionDecl*>(declaration)) : nullptr;
    }
    [[nodiscard]] static slang::DeclReflection::Kind GetDeclarationKind(slang::DeclReflection* declaration)noexcept{
        return declaration ? static_cast<slang::DeclReflection::Kind>(::spReflectionDecl_getKind(reinterpret_cast<SlangReflectionDecl*>(declaration))) : slang::DeclReflection::Kind::Unsupported;
    }
    [[nodiscard]] static u32 GetDeclarationChildCount(slang::DeclReflection* declaration)noexcept{
        return declaration ? ::spReflectionDecl_getChildrenCount(reinterpret_cast<SlangReflectionDecl*>(declaration)) : 0u;
    }
    [[nodiscard]] static slang::DeclReflection* GetDeclarationChild(slang::DeclReflection* declaration, const u32 index)noexcept{
        return declaration ? reinterpret_cast<slang::DeclReflection*>(::spReflectionDecl_getChild(reinterpret_cast<SlangReflectionDecl*>(declaration), index)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* GetDeclarationType(slang::DeclReflection* declaration)noexcept{
        return declaration ? reinterpret_cast<slang::TypeReflection*>(::spReflection_getTypeFromDecl(reinterpret_cast<SlangReflectionDecl*>(declaration))) : nullptr;
    }
    [[nodiscard]] static slang::VariableReflection* AsVariableDeclaration(slang::DeclReflection* declaration)noexcept{
        return declaration ? reinterpret_cast<slang::VariableReflection*>(::spReflectionDecl_castToVariable(reinterpret_cast<SlangReflectionDecl*>(declaration))) : nullptr;
    }
    [[nodiscard]] static slang::FunctionReflection* AsFunctionDeclaration(slang::DeclReflection* declaration)noexcept{
        return declaration ? reinterpret_cast<slang::FunctionReflection*>(::spReflectionDecl_castToFunction(reinterpret_cast<SlangReflectionDecl*>(declaration))) : nullptr;
    }
    [[nodiscard]] static slang::GenericReflection* AsGenericDeclaration(slang::DeclReflection* declaration)noexcept{
        return declaration ? reinterpret_cast<slang::GenericReflection*>(::spReflectionDecl_castToGeneric(reinterpret_cast<SlangReflectionDecl*>(declaration))) : nullptr;
    }
    [[nodiscard]] static b8 DeclarationHasModifier(slang::DeclReflection* declaration, const slang::Modifier::ID modifier)noexcept{
        return declaration && ::spReflectionDecl_findModifier(reinterpret_cast<SlangReflectionDecl*>(declaration), static_cast<SlangModifierID>(modifier)) != nullptr;
    }

    [[nodiscard]] static const char* GetFunctionName(slang::FunctionReflection* function)noexcept{
        return function ? ::spReflectionFunction_GetName(reinterpret_cast<SlangReflectionFunction*>(function)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* GetFunctionReturnType(slang::FunctionReflection* function)noexcept{
        return function ? reinterpret_cast<slang::TypeReflection*>(::spReflectionFunction_GetResultType(reinterpret_cast<SlangReflectionFunction*>(function))) : nullptr;
    }
    [[nodiscard]] static u32 GetFunctionParameterCount(slang::FunctionReflection* function)noexcept{
        return function ? ::spReflectionFunction_GetParameterCount(reinterpret_cast<SlangReflectionFunction*>(function)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* GetFunctionParameter(slang::FunctionReflection* function, const u32 index)noexcept{
        return function ? reinterpret_cast<slang::VariableReflection*>(::spReflectionFunction_GetParameter(reinterpret_cast<SlangReflectionFunction*>(function), index)) : nullptr;
    }
    [[nodiscard]] static b8 FunctionHasModifier(slang::FunctionReflection* function, const slang::Modifier::ID modifier)noexcept{
        return function && ::spReflectionFunction_FindModifier(reinterpret_cast<SlangReflectionFunction*>(function), static_cast<SlangModifierID>(modifier)) != nullptr;
    }
    [[nodiscard]] static b8 IsFunctionOverloaded(slang::FunctionReflection* function)noexcept{
        return function && ::spReflectionFunction_isOverloaded(reinterpret_cast<SlangReflectionFunction*>(function));
    }
    [[nodiscard]] static u32 GetFunctionOverloadCount(slang::FunctionReflection* function)noexcept{
        return function ? ::spReflectionFunction_getOverloadCount(reinterpret_cast<SlangReflectionFunction*>(function)) : 0u;
    }
    [[nodiscard]] static slang::FunctionReflection* GetFunctionOverload(slang::FunctionReflection* function, const u32 index)noexcept{
        return function ? reinterpret_cast<slang::FunctionReflection*>(::spReflectionFunction_getOverload(reinterpret_cast<SlangReflectionFunction*>(function), index)) : nullptr;
    }

    [[nodiscard]] static u32 GetGenericTypeParameterCount(slang::GenericReflection* generic)noexcept{
        return generic ? ::spReflectionGeneric_GetTypeParameterCount(reinterpret_cast<SlangReflectionGeneric*>(generic)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* GetGenericTypeParameter(slang::GenericReflection* generic, const u32 index)noexcept{
        return generic ? reinterpret_cast<slang::VariableReflection*>(::spReflectionGeneric_GetTypeParameter(reinterpret_cast<SlangReflectionGeneric*>(generic), index)) : nullptr;
    }
    [[nodiscard]] static u32 GetGenericValueParameterCount(slang::GenericReflection* generic)noexcept{
        return generic ? ::spReflectionGeneric_GetValueParameterCount(reinterpret_cast<SlangReflectionGeneric*>(generic)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* GetGenericValueParameter(slang::GenericReflection* generic, const u32 index)noexcept{
        return generic ? reinterpret_cast<slang::VariableReflection*>(::spReflectionGeneric_GetValueParameter(reinterpret_cast<SlangReflectionGeneric*>(generic), index)) : nullptr;
    }
    [[nodiscard]] static u32 GetGenericTypeParameterConstraintCount(slang::GenericReflection* generic, slang::VariableReflection* typeParameter)noexcept{
        return (generic && typeParameter) ? ::spReflectionGeneric_GetTypeParameterConstraintCount(reinterpret_cast<SlangReflectionGeneric*>(generic), reinterpret_cast<SlangReflectionVariable*>(typeParameter)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* GetGenericTypeParameterConstraintType(slang::GenericReflection* generic, slang::VariableReflection* typeParameter, const u32 index)noexcept{
        return (generic && typeParameter) ? reinterpret_cast<slang::TypeReflection*>(::spReflectionGeneric_GetTypeParameterConstraintType(reinterpret_cast<SlangReflectionGeneric*>(generic), reinterpret_cast<SlangReflectionVariable*>(typeParameter), index)) : nullptr;
    }
    [[nodiscard]] static slang::DeclReflection* GetGenericInnerDeclaration(slang::GenericReflection* generic)noexcept{
        return generic ? reinterpret_cast<slang::DeclReflection*>(::spReflectionGeneric_GetInnerDecl(reinterpret_cast<SlangReflectionGeneric*>(generic))) : nullptr;
    }
    [[nodiscard]] static SlangDeclKind GetGenericInnerKind(slang::GenericReflection* generic)noexcept{
        return generic ? ::spReflectionGeneric_GetInnerKind(reinterpret_cast<SlangReflectionGeneric*>(generic)) : SLANG_DECL_KIND_UNSUPPORTED_FOR_REFLECTION;
    }

    [[nodiscard]] static const char* GetVariableName(slang::VariableReflection* variable)noexcept{
        return variable ? ::spReflectionVariable_GetName(reinterpret_cast<SlangReflectionVariable*>(variable)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* GetVariableType(slang::VariableReflection* variable)noexcept{
        return variable ? reinterpret_cast<slang::TypeReflection*>(::spReflectionVariable_GetType(reinterpret_cast<SlangReflectionVariable*>(variable))) : nullptr;
    }
    [[nodiscard]] static b8 VariableHasModifier(slang::VariableReflection* variable, const slang::Modifier::ID modifier)noexcept{
        return variable && ::spReflectionVariable_FindModifier(reinterpret_cast<SlangReflectionVariable*>(variable), static_cast<SlangModifierID>(modifier)) != nullptr;
    }
    [[nodiscard]] static b8 VariableHasDefaultValue(slang::VariableReflection* variable)noexcept{
        return variable && ::spReflectionVariable_HasDefaultValue(reinterpret_cast<SlangReflectionVariable*>(variable));
    }
    [[nodiscard]] static b8 TryGetDefaultIntegerValue(slang::VariableReflection* variable, i64& outValue)noexcept{
        if(!variable)
            return false;
        int64_t defaultValue = 0;
        if(SLANG_FAILED(::spReflectionVariable_GetDefaultValueInt(reinterpret_cast<SlangReflectionVariable*>(variable), &defaultValue)))
            return false;
        outValue = static_cast<i64>(defaultValue);
        return true;
    }

    [[nodiscard]] static slang::TypeReflection::Kind GetTypeKind(slang::TypeReflection* type)noexcept{
        return type ? static_cast<slang::TypeReflection::Kind>(::spReflectionType_GetKind(reinterpret_cast<SlangReflectionType*>(type))) : slang::TypeReflection::Kind::None;
    }
    [[nodiscard]] static u32 GetTypeFieldCount(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetFieldCount(reinterpret_cast<SlangReflectionType*>(type)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* GetTypeField(slang::TypeReflection* type, const u32 index)noexcept{
        return type ? reinterpret_cast<slang::VariableReflection*>(::spReflectionType_GetFieldByIndex(reinterpret_cast<SlangReflectionType*>(type), index)) : nullptr;
    }
    [[nodiscard]] static usize GetTypeElementCount(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetElementCount(reinterpret_cast<SlangReflectionType*>(type)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* GetElementType(slang::TypeReflection* type)noexcept{
        return type ? reinterpret_cast<slang::TypeReflection*>(::spReflectionType_GetElementType(reinterpret_cast<SlangReflectionType*>(type))) : nullptr;
    }
    [[nodiscard]] static u32 GetTypeRowCount(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetRowCount(reinterpret_cast<SlangReflectionType*>(type)) : 0u;
    }
    [[nodiscard]] static u32 GetTypeColumnCount(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetColumnCount(reinterpret_cast<SlangReflectionType*>(type)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection::ScalarType GetScalarType(slang::TypeReflection* type)noexcept{
        return type ? static_cast<slang::TypeReflection::ScalarType>(::spReflectionType_GetScalarType(reinterpret_cast<SlangReflectionType*>(type))) : slang::TypeReflection::ScalarType::None;
    }
    [[nodiscard]] static slang::TypeReflection* GetResourceResultType(slang::TypeReflection* type)noexcept{
        return type ? reinterpret_cast<slang::TypeReflection*>(::spReflectionType_GetResourceResultType(reinterpret_cast<SlangReflectionType*>(type))) : nullptr;
    }
    [[nodiscard]] static SlangResourceShape GetResourceShape(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetResourceShape(reinterpret_cast<SlangReflectionType*>(type)) : SLANG_RESOURCE_NONE;
    }
    [[nodiscard]] static SlangResourceAccess GetResourceAccess(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetResourceAccess(reinterpret_cast<SlangReflectionType*>(type)) : SLANG_RESOURCE_ACCESS_NONE;
    }
    [[nodiscard]] static const char* GetTypeName(slang::TypeReflection* type)noexcept{
        return type ? ::spReflectionType_GetName(reinterpret_cast<SlangReflectionType*>(type)) : nullptr;
    }
    [[nodiscard]] static u32 GetSpecializedTypeArgumentCount(slang::TypeReflection* type)noexcept{
        if(!type)
            return 0u;
        const int count = ::spReflectionType_getSpecializedTypeArgCount(reinterpret_cast<SlangReflectionType*>(type));
        return count > 0 ? static_cast<u32>(count) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* GetSpecializedTypeArgument(slang::TypeReflection* type, const u32 index)noexcept{
        if(!type)
            return nullptr;
        return reinterpret_cast<slang::TypeReflection*>(::spReflectionType_getSpecializedTypeArgType(reinterpret_cast<SlangReflectionType*>(type), static_cast<int>(index)));
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangLoadedModule{
    Slang::ComPtr<slang::ISession> session;
    slang::IModule* module = nullptr;
    MString resolvedPath;
    MVector<MString> dependencies;


public:
    explicit SlangLoadedModule(MetaArena& arena)noexcept
        : resolvedPath(arena)
        , dependencies(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SlangRuntime{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ResolveHeaderFile(
    MStringView rawHeaderPath,
    Span<const MString> searchDirectories,
    MetaArena& arena,
    MString& outResolvedPath,
    MString& outError
);

[[nodiscard]] b8 LoadModuleFromFile(
    MStringView rawHeaderPath,
    Span<const MString> searchDirectories,
    Span<const MString> defines,
    MetaArena& arena,
    SlangLoadedModule& outModule,
    MString& outError
);

void BuildSearchDirectories(
    MStringView virtualFilePath,
    Span<const MString> explicitDirs,
    MetaArena& arena,
    MVector<MString>& outDirs
);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

