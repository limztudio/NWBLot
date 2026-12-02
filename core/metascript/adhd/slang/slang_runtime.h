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
    [[nodiscard]] static const char* declName(slang::DeclReflection* d)noexcept{
        return d ? ::spReflectionDecl_getName(reinterpret_cast<SlangReflectionDecl*>(d)) : nullptr;
    }
    [[nodiscard]] static slang::DeclReflection::Kind declKind(slang::DeclReflection* d)noexcept{
        return d ? static_cast<slang::DeclReflection::Kind>(::spReflectionDecl_getKind(reinterpret_cast<SlangReflectionDecl*>(d))) : slang::DeclReflection::Kind::Unsupported;
    }
    [[nodiscard]] static u32 declChildCount(slang::DeclReflection* d)noexcept{
        return d ? ::spReflectionDecl_getChildrenCount(reinterpret_cast<SlangReflectionDecl*>(d)) : 0u;
    }
    [[nodiscard]] static slang::DeclReflection* declChild(slang::DeclReflection* d, const u32 i)noexcept{
        return d ? reinterpret_cast<slang::DeclReflection*>(::spReflectionDecl_getChild(reinterpret_cast<SlangReflectionDecl*>(d), i)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* declType(slang::DeclReflection* d)noexcept{
        return d ? reinterpret_cast<slang::TypeReflection*>(::spReflection_getTypeFromDecl(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] static slang::VariableReflection* declAsVariable(slang::DeclReflection* d)noexcept{
        return d ? reinterpret_cast<slang::VariableReflection*>(::spReflectionDecl_castToVariable(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] static slang::FunctionReflection* declAsFunction(slang::DeclReflection* d)noexcept{
        return d ? reinterpret_cast<slang::FunctionReflection*>(::spReflectionDecl_castToFunction(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] static slang::GenericReflection* declAsGeneric(slang::DeclReflection* d)noexcept{
        return d ? reinterpret_cast<slang::GenericReflection*>(::spReflectionDecl_castToGeneric(reinterpret_cast<SlangReflectionDecl*>(d))) : nullptr;
    }
    [[nodiscard]] static b8 declHasModifier(slang::DeclReflection* d, const slang::Modifier::ID id)noexcept{
        return d && ::spReflectionDecl_findModifier(reinterpret_cast<SlangReflectionDecl*>(d), static_cast<SlangModifierID>(id)) != nullptr;
    }

    [[nodiscard]] static const char* fnName(slang::FunctionReflection* f)noexcept{
        return f ? ::spReflectionFunction_GetName(reinterpret_cast<SlangReflectionFunction*>(f)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* fnReturnType(slang::FunctionReflection* f)noexcept{
        return f ? reinterpret_cast<slang::TypeReflection*>(::spReflectionFunction_GetResultType(reinterpret_cast<SlangReflectionFunction*>(f))) : nullptr;
    }
    [[nodiscard]] static u32 fnParamCount(slang::FunctionReflection* f)noexcept{
        return f ? ::spReflectionFunction_GetParameterCount(reinterpret_cast<SlangReflectionFunction*>(f)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* fnParam(slang::FunctionReflection* f, const u32 i)noexcept{
        return f ? reinterpret_cast<slang::VariableReflection*>(::spReflectionFunction_GetParameter(reinterpret_cast<SlangReflectionFunction*>(f), i)) : nullptr;
    }
    [[nodiscard]] static b8 fnHasModifier(slang::FunctionReflection* f, const slang::Modifier::ID id)noexcept{
        return f && ::spReflectionFunction_FindModifier(reinterpret_cast<SlangReflectionFunction*>(f), static_cast<SlangModifierID>(id)) != nullptr;
    }
    [[nodiscard]] static b8 fnOverloaded(slang::FunctionReflection* f)noexcept{
        return f && ::spReflectionFunction_isOverloaded(reinterpret_cast<SlangReflectionFunction*>(f));
    }
    [[nodiscard]] static u32 fnOverloadCount(slang::FunctionReflection* f)noexcept{
        return f ? ::spReflectionFunction_getOverloadCount(reinterpret_cast<SlangReflectionFunction*>(f)) : 0u;
    }
    [[nodiscard]] static slang::FunctionReflection* fnOverload(slang::FunctionReflection* f, const u32 i)noexcept{
        return f ? reinterpret_cast<slang::FunctionReflection*>(::spReflectionFunction_getOverload(reinterpret_cast<SlangReflectionFunction*>(f), i)) : nullptr;
    }

    [[nodiscard]] static const char* genName(slang::GenericReflection* g)noexcept{
        return g ? ::spReflectionGeneric_GetName(reinterpret_cast<SlangReflectionGeneric*>(g)) : nullptr;
    }
    [[nodiscard]] static u32 genTypeParamCount(slang::GenericReflection* g)noexcept{
        return g ? ::spReflectionGeneric_GetTypeParameterCount(reinterpret_cast<SlangReflectionGeneric*>(g)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* genTypeParam(slang::GenericReflection* g, const u32 i)noexcept{
        return g ? reinterpret_cast<slang::VariableReflection*>(::spReflectionGeneric_GetTypeParameter(reinterpret_cast<SlangReflectionGeneric*>(g), i)) : nullptr;
    }
    [[nodiscard]] static u32 genValueParamCount(slang::GenericReflection* g)noexcept{
        return g ? ::spReflectionGeneric_GetValueParameterCount(reinterpret_cast<SlangReflectionGeneric*>(g)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* genValueParam(slang::GenericReflection* g, const u32 i)noexcept{
        return g ? reinterpret_cast<slang::VariableReflection*>(::spReflectionGeneric_GetValueParameter(reinterpret_cast<SlangReflectionGeneric*>(g), i)) : nullptr;
    }
    [[nodiscard]] static u32 genTypeParamConstraintCount(slang::GenericReflection* g, slang::VariableReflection* tp)noexcept{
        return (g && tp) ? ::spReflectionGeneric_GetTypeParameterConstraintCount(reinterpret_cast<SlangReflectionGeneric*>(g), reinterpret_cast<SlangReflectionVariable*>(tp)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* genTypeParamConstraintType(slang::GenericReflection* g, slang::VariableReflection* tp, const u32 i)noexcept{
        return (g && tp) ? reinterpret_cast<slang::TypeReflection*>(::spReflectionGeneric_GetTypeParameterConstraintType(reinterpret_cast<SlangReflectionGeneric*>(g), reinterpret_cast<SlangReflectionVariable*>(tp), i)) : nullptr;
    }
    [[nodiscard]] static slang::DeclReflection* genInnerDecl(slang::GenericReflection* g)noexcept{
        return g ? reinterpret_cast<slang::DeclReflection*>(::spReflectionGeneric_GetInnerDecl(reinterpret_cast<SlangReflectionGeneric*>(g))) : nullptr;
    }
    [[nodiscard]] static SlangDeclKind genInnerKind(slang::GenericReflection* g)noexcept{
        return g ? ::spReflectionGeneric_GetInnerKind(reinterpret_cast<SlangReflectionGeneric*>(g)) : SLANG_DECL_KIND_UNSUPPORTED_FOR_REFLECTION;
    }

    [[nodiscard]] static const char* varName(slang::VariableReflection* v)noexcept{
        return v ? ::spReflectionVariable_GetName(reinterpret_cast<SlangReflectionVariable*>(v)) : nullptr;
    }
    [[nodiscard]] static slang::TypeReflection* varType(slang::VariableReflection* v)noexcept{
        return v ? reinterpret_cast<slang::TypeReflection*>(::spReflectionVariable_GetType(reinterpret_cast<SlangReflectionVariable*>(v))) : nullptr;
    }
    [[nodiscard]] static b8 varHasModifier(slang::VariableReflection* v, const slang::Modifier::ID id)noexcept{
        return v && ::spReflectionVariable_FindModifier(reinterpret_cast<SlangReflectionVariable*>(v), static_cast<SlangModifierID>(id)) != nullptr;
    }
    [[nodiscard]] static b8 varHasDefault(slang::VariableReflection* v)noexcept{
        return v && ::spReflectionVariable_HasDefaultValue(reinterpret_cast<SlangReflectionVariable*>(v));
    }
    [[nodiscard]] static b8 varDefaultInt(slang::VariableReflection* v, i64& outValue)noexcept{
        if(!v)
            return false;
        int64_t val = 0;
        if(SLANG_FAILED(::spReflectionVariable_GetDefaultValueInt(reinterpret_cast<SlangReflectionVariable*>(v), &val)))
            return false;
        outValue = static_cast<i64>(val);
        return true;
    }
    [[nodiscard]] static b8 varDefaultFloat(slang::VariableReflection* v, f32& outValue)noexcept{
        if(!v)
            return false;
        float val = 0.0f;
        if(SLANG_FAILED(::spReflectionVariable_GetDefaultValueFloat(reinterpret_cast<SlangReflectionVariable*>(v), &val)))
            return false;
        outValue = val;
        return true;
    }

    [[nodiscard]] static slang::TypeReflection::Kind typeKind(slang::TypeReflection* t)noexcept{
        return t ? static_cast<slang::TypeReflection::Kind>(::spReflectionType_GetKind(reinterpret_cast<SlangReflectionType*>(t))) : slang::TypeReflection::Kind::None;
    }
    [[nodiscard]] static u32 typeFieldCount(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetFieldCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] static slang::VariableReflection* typeField(slang::TypeReflection* t, const u32 i)noexcept{
        return t ? reinterpret_cast<slang::VariableReflection*>(::spReflectionType_GetFieldByIndex(reinterpret_cast<SlangReflectionType*>(t), i)) : nullptr;
    }
    [[nodiscard]] static usize typeElementCount(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetElementCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* typeElementType(slang::TypeReflection* t)noexcept{
        return t ? reinterpret_cast<slang::TypeReflection*>(::spReflectionType_GetElementType(reinterpret_cast<SlangReflectionType*>(t))) : nullptr;
    }
    [[nodiscard]] static u32 typeRowCount(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetRowCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] static u32 typeColumnCount(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetColumnCount(reinterpret_cast<SlangReflectionType*>(t)) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection::ScalarType typeScalar(slang::TypeReflection* t)noexcept{
        return t ? static_cast<slang::TypeReflection::ScalarType>(::spReflectionType_GetScalarType(reinterpret_cast<SlangReflectionType*>(t))) : slang::TypeReflection::ScalarType::None;
    }
    [[nodiscard]] static slang::TypeReflection* typeResourceResult(slang::TypeReflection* t)noexcept{
        return t ? reinterpret_cast<slang::TypeReflection*>(::spReflectionType_GetResourceResultType(reinterpret_cast<SlangReflectionType*>(t))) : nullptr;
    }
    [[nodiscard]] static SlangResourceShape typeResourceShape(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetResourceShape(reinterpret_cast<SlangReflectionType*>(t)) : SLANG_RESOURCE_NONE;
    }
    [[nodiscard]] static SlangResourceAccess typeResourceAccess(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetResourceAccess(reinterpret_cast<SlangReflectionType*>(t)) : SLANG_RESOURCE_ACCESS_NONE;
    }
    [[nodiscard]] static const char* typeName(slang::TypeReflection* t)noexcept{
        return t ? ::spReflectionType_GetName(reinterpret_cast<SlangReflectionType*>(t)) : nullptr;
    }
    [[nodiscard]] static u32 typeSpecializedArgCount(slang::TypeReflection* t)noexcept{
        if(!t)
            return 0u;
        const int count = ::spReflectionType_getSpecializedTypeArgCount(reinterpret_cast<SlangReflectionType*>(t));
        return count > 0 ? static_cast<u32>(count) : 0u;
    }
    [[nodiscard]] static slang::TypeReflection* typeSpecializedArgType(slang::TypeReflection* t, const u32 i)noexcept{
        if(!t)
            return nullptr;
        return reinterpret_cast<slang::TypeReflection*>(::spReflectionType_getSpecializedTypeArgType(reinterpret_cast<SlangReflectionType*>(t), static_cast<int>(i)));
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

