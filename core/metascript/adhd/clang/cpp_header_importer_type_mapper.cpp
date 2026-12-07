// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_header_importer_internal.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace CppHeaderImportDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_cpp_header_importer_type_mapper{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] MString ExtractTopLevelNamespace(MetaArena& arena, CXCursor cursor){
    MString topNs{arena};
    CXCursor parent = ::clang_getCursorSemanticParent(cursor);
    for(u32 guard = 0u; guard < 32u && !::clang_Cursor_isNull(parent); ++guard){
        const CXCursorKind pk = ::clang_getCursorKind(parent);
        if(pk == CXCursor_TranslationUnit || pk == CXCursor_InvalidFile)
            break;
        if(pk == CXCursor_Namespace){
            if(::clang_Cursor_isInlineNamespace(parent) == 0u){
                MString ns = ConsumeClangString(arena, ::clang_getCursorSpelling(parent));
                if(!ns.empty())
                    topNs = Move(ns);
            }
        }
        else if(pk != CXCursor_LinkageSpec && pk != CXCursor_UnexposedDecl){
            break;
        }
        parent = ::clang_getCursorSemanticParent(parent);
    }
    return topNs;
}

[[nodiscard]] MStringView MapCanonicalDirectType(MetaArena& arena, const CXType canonical, const CXCursor canonDecl){
    if(::clang_Cursor_isNull(canonDecl) || ::clang_getCursorKind(canonDecl) == CXCursor_NoDeclFound)
        return {};

    const MString declName = ConsumeClangString(arena, ::clang_getCursorSpelling(canonDecl));
    const MString topNs = ExtractTopLevelNamespace(arena, canonDecl);
    const MStringView declView(declName.data(), declName.size());
    const MStringView nsView(topNs.data(), topNs.size());

    if(nsView == "std"){
        if(declView == "basic_string" || declView == "basic_string_view"){
            const CXType charType = ::clang_getCanonicalType(::clang_Type_getTemplateArgumentAsType(canonical, 0u));
            const b8 isView = (declView == "basic_string_view");
            if(charType.kind == CXType_Char_S || charType.kind == CXType_Char_U)
                return isView ? MStringView("AStringView") : MStringView("AString");
            if(charType.kind == CXType_WChar)
                return isView ? MStringView("WStringView") : MStringView("WString");
            return {};
        }
        if(declView == "error_code")
            return "ErrorCode";
        return {};
    }

    if(nsView.empty()){
        if(declView == "Path")
            return "Path";
        if(declView == "Name")
            return "Name";
    }
    return {};
}

[[nodiscard]] constexpr b8 IsUnsupportedCppTypeKind(const CXTypeKind kind)noexcept{
    switch(kind){
    case CXType_Pointer:
    case CXType_MemberPointer:
    case CXType_BlockPointer:
    case CXType_FunctionProto:
    case CXType_FunctionNoProto:
    case CXType_ConstantArray:
    case CXType_IncompleteArray:
    case CXType_VariableArray:
    case CXType_DependentSizedArray:
    case CXType_NullPtr:
    case CXType_Auto:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] b8 TypeRefContainsName(const TypeRef* const ref, const MStringView targetName)noexcept{
    if(!ref)
        return false;
    if(ref->name == targetName)
        return true;
    for(const TypeArg& targ : ref->templateArgs){
        if(TypeRefContainsName(targ.type, targetName))
            return true;
    }
    if(TypeRefContainsName(ref->funcReturnType, targetName))
        return true;
    for(const FuncParamType& fp : ref->funcParams){
        if(TypeRefContainsName(fp.type, targetName))
            return true;
    }
    return false;
}

void RewriteTemplateTypeRefNameInPlace(TypeRef* const ref, const MStringView oldName, const MStringView newName)noexcept{
    if(!ref)
        return;
    if(ref->name == oldName)
        ref->name = newName;
    for(TypeArg& targ : ref->templateArgs)
        RewriteTemplateTypeRefNameInPlace(targ.type, oldName, newName);
    RewriteTemplateTypeRefNameInPlace(ref->funcReturnType, oldName, newName);
    for(FuncParamType& fp : ref->funcParams)
        RewriteTemplateTypeRefNameInPlace(fp.type, oldName, newName);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 StartsWithCaseInsensitivePrefix(const MStringView fullPath, const MStringView prefix)noexcept{
    if(fullPath.size() < prefix.size())
        return false;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    for(usize i = 0u; i < prefix.size(); ++i){
        char a = fullPath[i];
        char b = prefix[i];
        if(a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if(b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if(a != b)
            return false;
    }
    return true;
#else
    return fullPath.substr(0u, prefix.size()) == prefix;
#endif
}

MString ConsumeClangString(MetaArena& arena, CXString cxStr){
    MString result{arena};
    if(const char* cstr = ::clang_getCString(cxStr))
        result.assign(cstr);
    ::clang_disposeString(cxStr);
    return result;
}

TypeRef* CloneTypeRefDeep(MetaArena& arena, const TypeRef* const src){
    if(!src)
        return nullptr;
    TypeRef* dst = AllocateAstNode<TypeRef>(arena);
    dst->name = InternArenaString(arena, src->name);
    dst->refMode = src->refMode;
    dst->funcCaptureBytes = src->funcCaptureBytes;
    dst->span = src->span;
    dst->isFuncType = src->isFuncType;
    dst->isAuto = src->isAuto;
    if(!src->templateArgs.empty()){
        dst->templateArgs.reserve(src->templateArgs.size());
        for(const TypeArg& targ : src->templateArgs){
            TypeArg copyArg;
            copyArg.type = CloneTypeRefDeep(arena, targ.type);
            copyArg.constantExpr = CloneConstantExpr(arena, targ.constantExpr, true);
            dst->templateArgs.push_back(copyArg);
        }
    }
    dst->funcReturnType = CloneTypeRefDeep(arena, src->funcReturnType);
    if(!src->funcParams.empty()){
        dst->funcParams.reserve(src->funcParams.size());
        for(const FuncParamType& fp : src->funcParams){
            FuncParamType copyFp;
            copyFp.mode = fp.mode;
            copyFp.type = CloneTypeRefDeep(arena, fp.type);
            dst->funcParams.push_back(copyFp);
        }
    }
    return dst;
}

TypeRef* RewriteTemplateTypeRefName(MetaArena& arena, TypeRef* const ref, const MStringView oldName, const MStringView newName){
    if(!__hidden_cpp_header_importer_type_mapper::TypeRefContainsName(ref, oldName))
        return ref;
    TypeRef* cloned = CloneTypeRefDeep(arena, ref);
    __hidden_cpp_header_importer_type_mapper::RewriteTemplateTypeRefNameInPlace(cloned, oldName, newName);
    return cloned;
}

MStringView MapRawBuiltinScalarKind(const CXTypeKind kind)noexcept{
    switch(kind){
    case CXType_Void: return BuiltinTypeSemantics::VoidTypeName();
    case CXType_Bool: return BuiltinTypeSemantics::BoolScalarTypeName();
    case CXType_Char_S:
    case CXType_SChar: return BuiltinTypeSemantics::FindIntegerScalarTypeName(1u, true);
    case CXType_Char_U:
    case CXType_UChar: return BuiltinTypeSemantics::FindIntegerScalarTypeName(1u, false);
    case CXType_Short: return BuiltinTypeSemantics::FindIntegerScalarTypeName(2u, true);
    case CXType_UShort: return BuiltinTypeSemantics::FindIntegerScalarTypeName(2u, false);
    case CXType_Int: return BuiltinTypeSemantics::FindIntegerScalarTypeName(4u, true);
    case CXType_UInt: return BuiltinTypeSemantics::FindIntegerScalarTypeName(4u, false);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    case CXType_Long: return BuiltinTypeSemantics::FindIntegerScalarTypeName(4u, true);
    case CXType_ULong: return BuiltinTypeSemantics::FindIntegerScalarTypeName(4u, false);
#else
    case CXType_Long: return BuiltinTypeSemantics::FindPointerSizedIntScalarTypeName(true);
    case CXType_ULong: return BuiltinTypeSemantics::FindPointerSizedIntScalarTypeName(false);
#endif
    case CXType_LongLong: return BuiltinTypeSemantics::FindIntegerScalarTypeName(8u, true);
    case CXType_ULongLong: return BuiltinTypeSemantics::FindIntegerScalarTypeName(8u, false);
    case CXType_Float: return BuiltinTypeSemantics::FindFloatScalarTypeName(4u);
    case CXType_Double: return BuiltinTypeSemantics::FindFloatScalarTypeName(8u);
    default: return {};
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


TypeRef* ImporterContext::mapGenericContainerType(
    CXType type,
    CXType canonical,
    const ParamPassingMode::Enum refMode,
    const u32 depth,
    b8& outWasGenericContainer
){
    outWasGenericContainer = false;

    CXCursor canonDecl = ::clang_getTypeDeclaration(canonical);
    if(::clang_Cursor_isNull(canonDecl) || ::clang_getCursorKind(canonDecl) == CXCursor_NoDeclFound)
        canonDecl = ::clang_getTypeDeclaration(type);
    if(::clang_Cursor_isNull(canonDecl) || ::clang_getCursorKind(canonDecl) == CXCursor_NoDeclFound)
        return nullptr;

    const MString declName = ConsumeClangString(m_arena, ::clang_getCursorSpelling(canonDecl));
    const MString topNs = __hidden_cpp_header_importer_type_mapper::ExtractTopLevelNamespace(m_arena, canonDecl);
    const MStringView adhdName = CppImporterSemantics::FindCanonicalContainer(
        MStringView(topNs.data(), topNs.size()),
        MStringView(declName.data(), declName.size())
    );
    if(adhdName.empty())
        return nullptr;

    const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(adhdName);
    if(!genericInfo)
        return nullptr;

    outWasGenericContainer = true;

    CXType argSourceType = type;
    int numTArgs = ::clang_Type_getNumTemplateArguments(argSourceType);
    if(numTArgs <= 0 && canonical.kind != CXType_Invalid){
        argSourceType = canonical;
        numTArgs = ::clang_Type_getNumTemplateArguments(argSourceType);
    }
    if(numTArgs <= 0)
        return nullptr;

    TypeRef* ref = AllocateAstNode<TypeRef>(m_arena);
    ref->name = adhdName;
    ref->refMode = refMode;

    if(genericInfo->paramKind == GenericParamKind::TypeAndCount){
        CXType arg0 = ::clang_Type_getTemplateArgumentAsType(argSourceType, 0u);
        if(arg0.kind == CXType_Invalid && canonical.kind != CXType_Invalid)
            arg0 = ::clang_Type_getTemplateArgumentAsType(canonical, 0u);
        if(arg0.kind == CXType_Invalid)
            return nullptr;
        TypeRef* mapped0 = mapType(arg0, false, depth + 1u);
        if(!mapped0)
            return nullptr;
        TypeArg t0;
        t0.type = mapped0;
        ref->templateArgs.push_back(t0);

        CXCursor specDecl = ::clang_getTypeDeclaration(canonical);
        if(::clang_Cursor_isNull(specDecl) || ::clang_Cursor_getNumTemplateArguments(specDecl) < 2)
            specDecl = ::clang_getTypeDeclaration(type);
        const int cursorNumTArgs = ::clang_Cursor_getNumTemplateArguments(specDecl);
        if(cursorNumTArgs < 2 || ::clang_Cursor_getTemplateArgumentKind(specDecl, 1u) != CXTemplateArgumentKind_Integral){
            if(m_templateDeclDepth == 0u)
                reportImportError("failed to evaluate compile-time capacity for imported C++ bounded container");
            return nullptr;
        }
        const long long signedCap = ::clang_Cursor_getTemplateArgumentValue(specDecl, 1u);
        if(signedCap <= 0){
            reportImportError("imported C++ bounded container has non-positive compile-time capacity");
            return nullptr;
        }
        const u64 capVal = static_cast<u64>(::clang_Cursor_getTemplateArgumentUnsignedValue(specDecl, 1u));
        TypeArg t1;
        t1.constantExpr = MakeUnsignedLiteralExpr(m_arena, capVal, {}, false);
        ref->templateArgs.push_back(t1);
        return ref;
    }

    const u32 maxArgs = (genericInfo->paramKind == GenericParamKind::TwoType || genericInfo->paramKind == GenericParamKind::OneOrTwoType) ? 2u : 1u;
    const u32 requiredMinArgs = (genericInfo->paramKind == GenericParamKind::OneOrTwoType) ? 1u : maxArgs;
    if(static_cast<u32>(numTArgs) < requiredMinArgs)
        return nullptr;

    const u32 count = static_cast<u32>(numTArgs) < maxArgs ? static_cast<u32>(numTArgs) : maxArgs;
    for(u32 i = 0u; i < count; ++i){
        CXType argType = ::clang_Type_getTemplateArgumentAsType(argSourceType, i);
        if(argType.kind == CXType_Invalid && canonical.kind != CXType_Invalid)
            argType = ::clang_Type_getTemplateArgumentAsType(canonical, i);
        if(argType.kind == CXType_Invalid)
            return nullptr;
        TypeRef* mappedArg = mapType(argType, false, depth + 1u);
        if(!mappedArg)
            return nullptr;
        TypeArg targ;
        targ.type = mappedArg;
        ref->templateArgs.push_back(targ);
    }

    if(ref->templateArgs.size() < requiredMinArgs)
        return nullptr;

    return ref;
}

TypeRef* ImporterContext::mapType(CXType type, const b8 isParamContext, const u32 depth){
    if(type.kind == CXType_Invalid || depth > 12u)
        return nullptr;

    if(depth == 0u){
        const TypeCacheKey cacheKey{ static_cast<i32>(type.kind), static_cast<u8>(isParamContext ? 1u : 0u), type.data[0], type.data[1] };
        if(const auto it = m_typeCache.find(cacheKey); it != m_typeCache.end())
            return it->second;
        TypeRef* mapped = mapTypeUncached(type, isParamContext, depth);
        m_typeCache.emplace(cacheKey, mapped);
        return mapped;
    }

    return mapTypeUncached(type, isParamContext, depth);
}

TypeRef* ImporterContext::mapTypeUncached(CXType type, const b8 isParamContext, const u32 depth){
    ParamPassingMode::Enum refMode = ParamPassingMode::None;
    if(type.kind == CXType_LValueReference){
        const CXType pointee = ::clang_getNonReferenceType(type);
        const b8 isConstPointee = ::clang_isConstQualifiedType(pointee) != 0u;
        refMode = isConstPointee ? ParamPassingMode::In : ParamPassingMode::Mut;
        type = pointee;
    }
    else if(type.kind == CXType_RValueReference){
        const CXType pointee = ::clang_getNonReferenceType(type);
        refMode = isParamContext ? ParamPassingMode::In : ParamPassingMode::None;
        type = pointee;
    }

    type = ::clang_getUnqualifiedType(type);
    if(__hidden_cpp_header_importer_type_mapper::IsUnsupportedCppTypeKind(type.kind))
        return nullptr;

    const auto allocateNonGenericLeafType = [&](const MStringView name, const b8 dropInRefMode) -> TypeRef*{
        if(BuiltinTypeSemantics::IsVoidTypeName(name) && refMode != ParamPassingMode::None)
            return nullptr;
        TypeRef* ref = AllocateAstNode<TypeRef>(m_arena);
        ref->name = name;
        ref->refMode = (dropInRefMode && refMode == ParamPassingMode::In) ? ParamPassingMode::None : refMode;
        return ref;
    };

    if(const MStringView rawBuiltin = MapRawBuiltinScalarKind(type.kind); !rawBuiltin.empty())
        return allocateNonGenericLeafType(rawBuiltin, true);

    const CXType canonical = ::clang_getUnqualifiedType(::clang_getCanonicalType(type));
    if(__hidden_cpp_header_importer_type_mapper::IsUnsupportedCppTypeKind(canonical.kind))
        return nullptr;

    const CXCursor sugaredDecl = ::clang_getTypeDeclaration(type);
    if(!::clang_Cursor_isNull(sugaredDecl) && ::clang_getCursorKind(sugaredDecl) != CXCursor_NoDeclFound){
        const MString sugaredDeclName = ConsumeClangString(m_arena, ::clang_getCursorSpelling(sugaredDecl));
        if(const MStringView direct = CppImporterSemantics::MapDirectTypeName(MStringView(sugaredDeclName.data(), sugaredDeclName.size())); !direct.empty())
            return allocateNonGenericLeafType(direct, BuiltinTypeSemantics::IsScalarType(direct));
    }

    const CXCursor canonDecl = ::clang_getTypeDeclaration(canonical);
    if(const MStringView canonDirect = __hidden_cpp_header_importer_type_mapper::MapCanonicalDirectType(m_arena, canonical, canonDecl); !canonDirect.empty())
        return allocateNonGenericLeafType(canonDirect, false);

    b8 wasGenericContainer = false;
    if(TypeRef* genericRef = mapGenericContainerType(type, canonical, refMode, depth, wasGenericContainer))
        return genericRef;
    if(wasGenericContainer)
        return nullptr;

    if(const MStringView builtin = MapRawBuiltinScalarKind(canonical.kind); !builtin.empty())
        return allocateNonGenericLeafType(builtin, true);

    CXCursor declCursor = sugaredDecl;
    CXCursorKind dk = ::clang_Cursor_isNull(declCursor) ? CXCursor_NoDeclFound : ::clang_getCursorKind(declCursor);
    if(dk == CXCursor_NoDeclFound || dk == CXCursor_TypedefDecl || dk == CXCursor_TypeAliasDecl){
        declCursor = canonDecl;
        dk = ::clang_Cursor_isNull(declCursor) ? CXCursor_NoDeclFound : ::clang_getCursorKind(declCursor);
    }

    if(dk == CXCursor_StructDecl || dk == CXCursor_ClassDecl || dk == CXCursor_EnumDecl){
        if(::clang_Type_getNumTemplateArguments(canonical) > 0
            || ::clang_Type_getNumTemplateArguments(type) > 0
            || ::clang_Cursor_getNumTemplateArguments(declCursor) > 0)
            return nullptr;
        MStringView adhdName;
        MStringView dummyNs;
        MStringView dummyExport;
        b8 dummyDirect = false;
        b8 dummyFlag = false;
        if(formatDeclName(declCursor, adhdName, dummyNs, dummyExport, dummyDirect, dummyFlag)){
            TypeRef* ref = AllocateAstNode<TypeRef>(m_arena);
            ref->name = adhdName;
            ref->refMode = (dk == CXCursor_EnumDecl && refMode == ParamPassingMode::In) ? ParamPassingMode::None : refMode;
            return ref;
        }
    }

    if(type.kind == CXType_Unexposed && canonical.kind == CXType_Unexposed){
        const MString unqualSpell = ConsumeClangString(m_arena, ::clang_getTypeSpelling(type));
        const MStringView spellView(unqualSpell.data(), unqualSpell.size());
        if(spellView.find(CppImporterSemantics::s_VariadicPackToken) != MStringView::npos)
            return nullptr;
        if(IsAsciiIdentifier(spellView)
            && !CppImporterSemantics::IsInternalIdentifierName(spellView)
            && FindBuiltinGenericType(spellView) == nullptr
            && !CppImporterSemantics::IsUnmappedCppKeyword(spellView)
            && KeywordSemantics::FindProhibitedTypeKeywordError(spellView).empty()
        ){
            TypeRef* ref = AllocateAstNode<TypeRef>(m_arena);
            ref->name = InternArenaString(m_arena, spellView);
            ref->refMode = refMode;
            return ref;
        }
    }

    return nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
