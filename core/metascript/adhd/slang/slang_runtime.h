// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"

#pragma push_macro("interface")
#undef interface
#include <slang.h>
#include <slang-com-ptr.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangApi{
    using PFN_createGlobalSession2 = decltype(&::slang_createGlobalSession2);
    using PFN_declGetName = decltype(&::spReflectionDecl_getName);
    using PFN_declGetKind = decltype(&::spReflectionDecl_getKind);
    using PFN_declGetChildrenCount = decltype(&::spReflectionDecl_getChildrenCount);
    using PFN_declGetChild = decltype(&::spReflectionDecl_getChild);
    using PFN_declGetType = decltype(&::spReflection_getTypeFromDecl);
    using PFN_declCastToVariable = decltype(&::spReflectionDecl_castToVariable);
    using PFN_declCastToFunction = decltype(&::spReflectionDecl_castToFunction);
    using PFN_declCastToGeneric = decltype(&::spReflectionDecl_castToGeneric);
    using PFN_declFindModifier = decltype(&::spReflectionDecl_findModifier);
    using PFN_fnGetName = decltype(&::spReflectionFunction_GetName);
    using PFN_fnGetResultType = decltype(&::spReflectionFunction_GetResultType);
    using PFN_fnGetParameterCount = decltype(&::spReflectionFunction_GetParameterCount);
    using PFN_fnGetParameter = decltype(&::spReflectionFunction_GetParameter);
    using PFN_fnFindModifier = decltype(&::spReflectionFunction_FindModifier);
    using PFN_fnGetGenericContainer = decltype(&::spReflectionFunction_GetGenericContainer);
    using PFN_fnIsOverloaded = decltype(&::spReflectionFunction_isOverloaded);
    using PFN_fnGetOverloadCount = decltype(&::spReflectionFunction_getOverloadCount);
    using PFN_fnGetOverload = decltype(&::spReflectionFunction_getOverload);
    using PFN_genGetName = decltype(&::spReflectionGeneric_GetName);
    using PFN_genGetTypeParamCount = decltype(&::spReflectionGeneric_GetTypeParameterCount);
    using PFN_genGetTypeParam = decltype(&::spReflectionGeneric_GetTypeParameter);
    using PFN_genGetValueParamCount = decltype(&::spReflectionGeneric_GetValueParameterCount);
    using PFN_genGetValueParam = decltype(&::spReflectionGeneric_GetValueParameter);
    using PFN_genGetTypeParamConstraintCount = decltype(&::spReflectionGeneric_GetTypeParameterConstraintCount);
    using PFN_genGetTypeParamConstraintType = decltype(&::spReflectionGeneric_GetTypeParameterConstraintType);
    using PFN_genGetInnerDecl = decltype(&::spReflectionGeneric_GetInnerDecl);
    using PFN_genGetInnerKind = decltype(&::spReflectionGeneric_GetInnerKind);
    using PFN_varGetName = decltype(&::spReflectionVariable_GetName);
    using PFN_varGetType = decltype(&::spReflectionVariable_GetType);
    using PFN_varFindModifier = decltype(&::spReflectionVariable_FindModifier);
    using PFN_varHasDefaultValue = decltype(&::spReflectionVariable_HasDefaultValue);
    using PFN_varGetDefaultValueInt = decltype(&::spReflectionVariable_GetDefaultValueInt);
    using PFN_varGetDefaultValueFloat = decltype(&::spReflectionVariable_GetDefaultValueFloat);
    using PFN_typeGetKind = decltype(&::spReflectionType_GetKind);
    using PFN_typeGetFieldCount = decltype(&::spReflectionType_GetFieldCount);
    using PFN_typeGetFieldByIndex = decltype(&::spReflectionType_GetFieldByIndex);
    using PFN_typeGetElementCount = decltype(&::spReflectionType_GetElementCount);
    using PFN_typeGetElementType = decltype(&::spReflectionType_GetElementType);
    using PFN_typeGetRowCount = decltype(&::spReflectionType_GetRowCount);
    using PFN_typeGetColumnCount = decltype(&::spReflectionType_GetColumnCount);
    using PFN_typeGetScalarType = decltype(&::spReflectionType_GetScalarType);
    using PFN_typeGetResourceResultType = decltype(&::spReflectionType_GetResourceResultType);
    using PFN_typeGetResourceShape = decltype(&::spReflectionType_GetResourceShape);
    using PFN_typeGetResourceAccess = decltype(&::spReflectionType_GetResourceAccess);
    using PFN_typeGetName = decltype(&::spReflectionType_GetName);
    using PFN_typeGetSpecializedArgCount = decltype(&::spReflectionType_getSpecializedTypeArgCount);
    using PFN_typeGetSpecializedArgType = decltype(&::spReflectionType_getSpecializedTypeArgType);

    PFN_createGlobalSession2 createGlobalSession2 = nullptr;
    PFN_declGetName declGetName = nullptr;
    PFN_declGetKind declGetKind = nullptr;
    PFN_declGetChildrenCount declGetChildrenCount = nullptr;
    PFN_declGetChild declGetChild = nullptr;
    PFN_declGetType declGetType = nullptr;
    PFN_declCastToVariable declCastToVariable = nullptr;
    PFN_declCastToFunction declCastToFunction = nullptr;
    PFN_declCastToGeneric declCastToGeneric = nullptr;
    PFN_declFindModifier declFindModifier = nullptr;
    PFN_fnGetName fnGetName = nullptr;
    PFN_fnGetResultType fnGetResultType = nullptr;
    PFN_fnGetParameterCount fnGetParameterCount = nullptr;
    PFN_fnGetParameter fnGetParameter = nullptr;
    PFN_fnFindModifier fnFindModifier = nullptr;
    PFN_fnGetGenericContainer fnGetGenericContainer = nullptr;
    PFN_fnIsOverloaded fnIsOverloaded = nullptr;
    PFN_fnGetOverloadCount fnGetOverloadCount = nullptr;
    PFN_fnGetOverload fnGetOverload = nullptr;
    PFN_genGetName genGetName = nullptr;
    PFN_genGetTypeParamCount genGetTypeParamCount = nullptr;
    PFN_genGetTypeParam genGetTypeParam = nullptr;
    PFN_genGetValueParamCount genGetValueParamCount = nullptr;
    PFN_genGetValueParam genGetValueParam = nullptr;
    PFN_genGetTypeParamConstraintCount genGetTypeParamConstraintCount = nullptr;
    PFN_genGetTypeParamConstraintType genGetTypeParamConstraintType = nullptr;
    PFN_genGetInnerDecl genGetInnerDecl = nullptr;
    PFN_genGetInnerKind genGetInnerKind = nullptr;
    PFN_varGetName varGetName = nullptr;
    PFN_varGetType varGetType = nullptr;
    PFN_varFindModifier varFindModifier = nullptr;
    PFN_varHasDefaultValue varHasDefaultValue = nullptr;
    PFN_varGetDefaultValueInt varGetDefaultValueInt = nullptr;
    PFN_varGetDefaultValueFloat varGetDefaultValueFloat = nullptr;
    PFN_typeGetKind typeGetKind = nullptr;
    PFN_typeGetFieldCount typeGetFieldCount = nullptr;
    PFN_typeGetFieldByIndex typeGetFieldByIndex = nullptr;
    PFN_typeGetElementCount typeGetElementCount = nullptr;
    PFN_typeGetElementType typeGetElementType = nullptr;
    PFN_typeGetRowCount typeGetRowCount = nullptr;
    PFN_typeGetColumnCount typeGetColumnCount = nullptr;
    PFN_typeGetScalarType typeGetScalarType = nullptr;
    PFN_typeGetResourceResultType typeGetResourceResultType = nullptr;
    PFN_typeGetResourceShape typeGetResourceShape = nullptr;
    PFN_typeGetResourceAccess typeGetResourceAccess = nullptr;
    PFN_typeGetName typeGetName = nullptr;
    PFN_typeGetSpecializedArgCount typeGetSpecializedArgCount = nullptr;
    PFN_typeGetSpecializedArgType typeGetSpecializedArgType = nullptr;

    [[nodiscard]] const char* declName(slang::DeclReflection* d)const noexcept{
        return d ? declGetName(reinterpret_cast<SlangReflectionDecl*>(d)) : nullptr;
    }
    [[nodiscard]] slang::DeclReflection::Kind declKind(slang::DeclReflection* d)const noexcept{
        return d ? static_cast<slang::DeclReflection::Kind>(declGetKind(reinterpret_cast<SlangReflectionDecl*>(d))) : slang::DeclReflection::Kind::Unsupported;
    }
    [[nodiscard]] u32 declChildCount(slang::DeclReflection* d)const noexcept{
        return d ? declGetChildrenCount(reinterpret_cast<SlangReflectionDecl*>(d)) : 0u;
    }
    [[nodiscard]] slang::DeclReflection* declChild(slang::DeclReflection* d, const u32 i)const noexcept{
        return d ? reinterpret_cast<slang::DeclReflection*>(declGetChild(reinterpret_cast<SlangReflectionDecl*>(d), i)) : nullptr;
    }
    [[nodiscard]] slang::TypeReflection* declType(slang::DeclReflection* d)const noexcept{
        return d ? reinterpret_cast<slang::TypeReflection*>(declGetType(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] slang::VariableReflection* declAsVariable(slang::DeclReflection* d)const noexcept{
        return d ? reinterpret_cast<slang::VariableReflection*>(declCastToVariable(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] slang::FunctionReflection* declAsFunction(slang::DeclReflection* d)const noexcept{
        return d ? reinterpret_cast<slang::FunctionReflection*>(declCastToFunction(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] slang::GenericReflection* declAsGeneric(slang::DeclReflection* d)const noexcept{
        return d ? reinterpret_cast<slang::GenericReflection*>(declCastToGeneric(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] b8 declHasModifier(slang::DeclReflection* d, const slang::Modifier::ID id)const noexcept{
        return d && declFindModifier(reinterpret_cast<SlangReflectionDecl*>(d), static_cast<SlangModifierID>(id)) != nullptr;
    }

    [[nodiscard]] const char* fnName(slang::FunctionReflection* f)const noexcept{
        return f ? fnGetName(reinterpret_cast<SlangReflectionFunction*>(f)) : nullptr;
    }
    [[nodiscard]] slang::TypeReflection* fnReturnType(slang::FunctionReflection* f)const noexcept{
        return f ? reinterpret_cast<slang::TypeReflection*>(fnGetResultType(reinterpret_cast<SlangReflectionFunction*>(f))) : nullptr;
    }
    [[nodiscard]] u32 fnParamCount(slang::FunctionReflection* f)const noexcept{
        return f ? fnGetParameterCount(reinterpret_cast<SlangReflectionFunction*>(f)) : 0u;
    }
    [[nodiscard]] slang::VariableReflection* fnParam(slang::FunctionReflection* f, const u32 i)const noexcept{
        return f ? reinterpret_cast<slang::VariableReflection*>(fnGetParameter(reinterpret_cast<SlangReflectionFunction*>(f), i)) : nullptr;
    }
    [[nodiscard]] b8 fnHasModifier(slang::FunctionReflection* f, const slang::Modifier::ID id)const noexcept{
        return f && fnFindModifier(reinterpret_cast<SlangReflectionFunction*>(f), static_cast<SlangModifierID>(id)) != nullptr;
    }
    [[nodiscard]] b8 fnOverloaded(slang::FunctionReflection* f)const noexcept{
        return f && fnIsOverloaded(reinterpret_cast<SlangReflectionFunction*>(f));
    }
    [[nodiscard]] u32 fnOverloadCount(slang::FunctionReflection* f)const noexcept{
        return f ? fnGetOverloadCount(reinterpret_cast<SlangReflectionFunction*>(f)) : 0u;
    }
    [[nodiscard]] slang::FunctionReflection* fnOverload(slang::FunctionReflection* f, const u32 i)const noexcept{
        return f ? reinterpret_cast<slang::FunctionReflection*>(fnGetOverload(reinterpret_cast<SlangReflectionFunction*>(f), i)) : nullptr;
    }

    [[nodiscard]] const char* genName(slang::GenericReflection* g)const noexcept{
        return g ? genGetName(reinterpret_cast<SlangReflectionGeneric*>(g)) : nullptr;
    }
    [[nodiscard]] u32 genTypeParamCount(slang::GenericReflection* g)const noexcept{
        return g ? genGetTypeParamCount(reinterpret_cast<SlangReflectionGeneric*>(g)) : 0u;
    }
    [[nodiscard]] slang::VariableReflection* genTypeParam(slang::GenericReflection* g, const u32 i)const noexcept{
        return g ? reinterpret_cast<slang::VariableReflection*>(genGetTypeParam(reinterpret_cast<SlangReflectionGeneric*>(g), i)) : nullptr;
    }
    [[nodiscard]] u32 genValueParamCount(slang::GenericReflection* g)const noexcept{
        return g ? genGetValueParamCount(reinterpret_cast<SlangReflectionGeneric*>(g)) : 0u;
    }
    [[nodiscard]] slang::VariableReflection* genValueParam(slang::GenericReflection* g, const u32 i)const noexcept{
        return g ? reinterpret_cast<slang::VariableReflection*>(genGetValueParam(reinterpret_cast<SlangReflectionGeneric*>(g), i)) : nullptr;
    }
    [[nodiscard]] u32 genTypeParamConstraintCount(slang::GenericReflection* g, slang::VariableReflection* tp)const noexcept{
        return (g && tp) ? genGetTypeParamConstraintCount(reinterpret_cast<SlangReflectionGeneric*>(g), reinterpret_cast<SlangReflectionVariable*>(tp)) : 0u;
    }
    [[nodiscard]] slang::TypeReflection* genTypeParamConstraintType(slang::GenericReflection* g, slang::VariableReflection* tp, const u32 i)const noexcept{
        return (g && tp) ? reinterpret_cast<slang::TypeReflection*>(genGetTypeParamConstraintType(reinterpret_cast<SlangReflectionGeneric*>(g), reinterpret_cast<SlangReflectionVariable*>(tp), i)) : nullptr;
    }
    [[nodiscard]] slang::DeclReflection* genInnerDecl(slang::GenericReflection* g)const noexcept{
        return g ? reinterpret_cast<slang::DeclReflection*>(genGetInnerDecl(reinterpret_cast<SlangReflectionGeneric*>(g))) : nullptr;
    }
    [[nodiscard]] SlangDeclKind genInnerKind(slang::GenericReflection* g)const noexcept{
        return g ? genGetInnerKind(reinterpret_cast<SlangReflectionGeneric*>(g)) : SLANG_DECL_KIND_UNSUPPORTED_FOR_REFLECTION;
    }

    [[nodiscard]] const char* varName(slang::VariableReflection* v)const noexcept{
        return v ? varGetName(reinterpret_cast<SlangReflectionVariable*>(v)) : nullptr;
    }
    [[nodiscard]] slang::TypeReflection* varType(slang::VariableReflection* v)const noexcept{
        return v ? reinterpret_cast<slang::TypeReflection*>(varGetType(reinterpret_cast<SlangReflectionVariable*>(v))) : nullptr;
    }
    [[nodiscard]] b8 varHasModifier(slang::VariableReflection* v, const slang::Modifier::ID id)const noexcept{
        return v && varFindModifier(reinterpret_cast<SlangReflectionVariable*>(v), static_cast<SlangModifierID>(id)) != nullptr;
    }
    [[nodiscard]] b8 varHasDefault(slang::VariableReflection* v)const noexcept{
        return v && varHasDefaultValue(reinterpret_cast<SlangReflectionVariable*>(v));
    }
    [[nodiscard]] b8 varDefaultInt(slang::VariableReflection* v, i64& outValue)const noexcept{
        if(!v)
            return false;
        int64_t val = 0;
        if(SLANG_FAILED(varGetDefaultValueInt(reinterpret_cast<SlangReflectionVariable*>(v), &val)))
            return false;
        outValue = static_cast<i64>(val);
        return true;
    }
    [[nodiscard]] b8 varDefaultFloat(slang::VariableReflection* v, f32& outValue)const noexcept{
        if(!v)
            return false;
        float val = 0.0f;
        if(SLANG_FAILED(varGetDefaultValueFloat(reinterpret_cast<SlangReflectionVariable*>(v), &val)))
            return false;
        outValue = val;
        return true;
    }

    [[nodiscard]] slang::TypeReflection::Kind typeKind(slang::TypeReflection* t)const noexcept{
        return t ? static_cast<slang::TypeReflection::Kind>(typeGetKind(reinterpret_cast<SlangReflectionType*>(t))) : slang::TypeReflection::Kind::None;
    }
    [[nodiscard]] u32 typeFieldCount(slang::TypeReflection* t)const noexcept{
        return t ? typeGetFieldCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] slang::VariableReflection* typeField(slang::TypeReflection* t, const u32 i)const noexcept{
        return t ? reinterpret_cast<slang::VariableReflection*>(typeGetFieldByIndex(reinterpret_cast<SlangReflectionType*>(t), i)) : nullptr;
    }
    [[nodiscard]] usize typeElementCount(slang::TypeReflection* t)const noexcept{
        return t ? typeGetElementCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] slang::TypeReflection* typeElementType(slang::TypeReflection* t)const noexcept{
        return t ? reinterpret_cast<slang::TypeReflection*>(typeGetElementType(reinterpret_cast<SlangReflectionType*>(t))) : nullptr;
    }
    [[nodiscard]] u32 typeRowCount(slang::TypeReflection* t)const noexcept{
        return t ? typeGetRowCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] u32 typeColumnCount(slang::TypeReflection* t)const noexcept{
        return t ? typeGetColumnCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] slang::TypeReflection::ScalarType typeScalar(slang::TypeReflection* t)const noexcept{
        return t ? static_cast<slang::TypeReflection::ScalarType>(typeGetScalarType(reinterpret_cast<SlangReflectionType*>(t))) : slang::TypeReflection::ScalarType::None;
    }
    [[nodiscard]] slang::TypeReflection* typeResourceResult(slang::TypeReflection* t)const noexcept{
        return t ? reinterpret_cast<slang::TypeReflection*>(typeGetResourceResultType(reinterpret_cast<SlangReflectionType*>(t))) : nullptr;
    }
    [[nodiscard]] SlangResourceShape typeResourceShape(slang::TypeReflection* t)const noexcept{
        return t ? typeGetResourceShape(reinterpret_cast<SlangReflectionType*>(t)) : SLANG_RESOURCE_NONE;
    }
    [[nodiscard]] SlangResourceAccess typeResourceAccess(slang::TypeReflection* t)const noexcept{
        return t ? typeGetResourceAccess(reinterpret_cast<SlangReflectionType*>(t)) : SLANG_RESOURCE_ACCESS_NONE;
    }
    [[nodiscard]] const char* typeName(slang::TypeReflection* t)const noexcept{
        return t ? typeGetName(reinterpret_cast<SlangReflectionType*>(t)) : nullptr;
    }
    [[nodiscard]] u32 typeSpecializedArgCount(slang::TypeReflection* t)const noexcept{
        if(!t || !typeGetSpecializedArgCount)
            return 0u;
        const int count = typeGetSpecializedArgCount(reinterpret_cast<SlangReflectionType*>(t));
        return count > 0 ? static_cast<u32>(count) : 0u;
    }
    [[nodiscard]] slang::TypeReflection* typeSpecializedArgType(slang::TypeReflection* t, const u32 i)const noexcept{
        if(!t || !typeGetSpecializedArgType)
            return nullptr;
        return reinterpret_cast<slang::TypeReflection*>(typeGetSpecializedArgType(reinterpret_cast<SlangReflectionType*>(t), static_cast<int>(i)));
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
    const SlangApi*& outApi,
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
