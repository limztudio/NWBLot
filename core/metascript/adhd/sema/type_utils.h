// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "const_eval.h"
#include "../ast/keyword_semantics.h"
#include "../ast/builtin_type_semantics.h"

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GenericParamKind{
    enum Enum : u8{
        SingleType,
        TwoType,
        OneOrTwoType,
        TypeAndCount,
        SingleConst,
    };
};

namespace InlineLayoutKind{
    enum Enum : u8{
        None = 0u,
        Atomic,
        Optional,
        Expected,
        Array,
        FixedVector,
    };
};

namespace ReflectedLinearKind{
    enum Enum : u8{
        None = 0u,
        DynamicBack,
        ForwardList,
        Set,
        FixedVector,
        FixedArray,
    };
};

namespace BuiltinMemberReturnRule{
    enum Enum : u8{
        None = 0u,
        FixedType,
        ReceiverType,
        FirstTypeArg,
        SecondTypeArgOrDefault,
    };
};

namespace BuiltinScalarPromotion{
    enum Enum : u8{
        None = 0u,
        Common,
        FloatingPoint,
    };
};

namespace BuiltinFunctionReturnRule{
    enum Enum : u8{
        FixedType,
        PromoteSimd,
        Select,
        LaneScalar,
        MatrixMultiply,
        Unexpected,
        CallTemplateArg0,
        CallTemplateArg0OrFixedType,
    };
};

namespace BuiltinFunctionArgRule{
    enum Enum : u16{
        Any,
        TextView,
        MutU64,
        MutU32,
        MutUsize,
        Integer,
        VectorSingleArg,
        MutVectorSingleArg,
        MatrixSingleArg,
        NameValue,
        F64Scalar,
        BoolScalar,
        U64Scalar,
        U32Scalar,
        F32Scalar,
        MutF32Scalar,
        MutF64Scalar,
        MutByteFixedVector,
        ReadableByteSequence,
        MutableByteSequence,
        MutableU32Sequence,
        MutableU64Sequence,
        MutableU64Array64,
        UsizeSpan,
        MutAny,
        MutString,
        PathValue,
        I64Scalar,
        MutTextBuffer,
        VectorDoubleArg,
        MutVectorDoubleArg,
        MatrixDoubleArg,
        MutMatrixSingleArg,
        MutMatrixDoubleArg,
        UnsignedInteger,
        HalfBitPattern,
        HalfSource,
        StaticCount,
    };
};

namespace SpecialFunctionKind{
    enum Enum : u8{
        None = 0u,
        Lerp,
        Rsqrt,
        IsFinite,
        Mul,
        Transpose,
    };
};

namespace SimdLaneZeroRuleKind{
    enum Enum : u8{
        None = 0u,
        Preserve2Or3LanesFromArg0,
        AtLeast3LanesFromTwoArgs,
        UnitZeroClampFromArg0,
    };
};

namespace SpecialMethodKind{
    enum Enum : u8{
        None = 0u,
        Substr,
        CheckedElementAccess,
        UnwrapValue,
        Deref,
        EcsEmplaceSystem,
        EcsEmplaceComponent,
        AssetLoadBinary,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BuiltinObjectTypeInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView slangExportName{};
    MStringView requiredHeader{};
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isArenaBacked = false;
    b8 isSelfDefaulted = false;
    b8 isNothrowDefaultConstructible = false;
    b8 isSmallValue = false;
    b8 isBorrowView = false;
    b8 isBinarySerializable = false;
    b8 isSingleValueCtor = false;
    b8 emitsBraceFieldInit = false;
    b8 isStringLike = false;
    b8 isStringSwitch = false;
    b8 isNonThreadSafeContainer = false;
    b8 isNwbMapKey = false;
    u8 arenaCtorMode = ArenaCtorMode::Default;
    b8 isCopyMoveConstructible = false;
    b8 isAssignable = false;
    b8 isAbstract = false;
    b8 isPolymorphicBase = false;
    b8 isEmptyBase = false;
    u8 formatArgWrapKind = 0u;
    Span<const TemplateParamDecl> templateParams{};
    b8 isShaderOnly = false;
};

struct BuiltinEnumInfo{
    MStringView adhdName{};
    MStringView cppTypeName{};
    MStringView cppScopeName{};
    MStringView requiredHeader{};
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isFlag = false;
    b8 isShaderOnly = false;
};

struct BuiltinEnumEntryInfo{
    MStringView adhdEnumName{};
    MStringView entryName{};
};

struct BuiltinGenericTypeInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView slangExportName{};
    MStringView requiredHeader{};
    GenericParamKind::Enum paramKind = GenericParamKind::SingleType;
    InlineLayoutKind::Enum inlineLayoutKind = InlineLayoutKind::None;
    ReflectedLinearKind::Enum reflectedLinearKind = ReflectedLinearKind::None;
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isArenaBacked = false;
    b8 isSelfDefaulted = false;
    b8 isSmallValue = false;
    b8 isBorrowView = false;
    b8 isBinarySerializable = false;
    b8 isSingleValueCtor = false;
    b8 emitsBraceFieldInit = false;
    b8 isNonThreadSafeContainer = false;
    b8 isNonRandomAccessContainer = false;
    b8 isIndexableSequence = false;
    b8 isReflectedMap = false;
    b8 isAssetHandle = false;
    b8 isCopyMoveConstructible = false;
    b8 emitsFirstTypeArgOnlyInCpp = false;
    b8 arenaFirstInCtor = false;
    b8 isMoveOnly = false;
    b8 isShaderOnly = false;
};

struct BuiltinNonCopyableBaseInterfaceInfo{
    MStringView ifaceName{};
    MStringView cppExportName{};
    b8 allowsMove = false;
};

struct PointerLikeGenericTypeEntry{
    MStringView adhdName{};
    b8 allowsInterfaceArg = false;
    b8 isSmartPtrDeref = false;
};

struct BuiltinBinaryHashTypeInfo{
    MStringView adhdName{};
    MStringView memberSuffix{};
};

struct BuiltinNwbValueTypeInfo{
    MStringView adhdName{};
    MStringView nwbCheckMethod{};
    MStringView nwbAccessorMethod{};
    MStringView valuePrefix{};
    MStringView valueSuffix{};
    MStringView directFieldPrefix{};
    MStringView directFieldSuffix{};
    MStringView optionalFieldPrefix{};
    MStringView optionalFieldSuffix{};
    b8 requiresNameAdmission = false;
};

struct BuiltinImplicitConversionInfo{
    MStringView fromTypeName{};
    MStringView toTypeName{};
    b8 propagatesFirstTypeArg = false;
};

struct BuiltinUnalignedVectorInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView laneScalarType{};
    u32 lanes = 0u;
    u32 altCtorArity = 0u;
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isHalfFloat = false;
};

struct BuiltinSimdVectorInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView xyzScalarType{};
    MStringView wScalarType{};
    MStringView regCppType{};
    MStringView loadCppFunc{};
    MStringView storeCppFunc{};
    u32 lanes = 0u;
    u32 altCtorArity = 0u;
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isFloatReg = false;
    b8 isDoubleReg = false;
    b8 isIntReg = false;
    b8 isSignedInt = false;
    b8 isMixed = false;
    b8 isShaderOnly = false;
};

struct BuiltinSimdMatrixInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView elemScalarType{};
    MStringView rowVectorType{};
    MStringView regCppType{};
    MStringView loadCppFunc{};
    MStringView storeCppFunc{};
    u32 elemCount = 0u;
    u32 byteSize = 0u;
    u32 byteAlign = 0u;
    b8 isDoubleReg = false;
};

struct BuiltinMemberMethodInfo{
    MStringView methodName{};
    MStringView returnTypeName{};
    BuiltinMemberReturnRule::Enum returnRule = BuiltinMemberReturnRule::None;
    b8 isMutating = false;
    b8 firstArgIsMut = false;
    b8 adaptsFirstArgToElement = false;
    b8 adaptsSecondArgToElement = false;
    b8 allowsCppUnwind = false;
};

struct BuiltinReceiverMethodInfo{
    MStringView receiverTypeName{};
    MStringView methodName{};
    MStringView returnTypeName{};
    MStringView returnTypeArgName{};
    MStringView returnNestedTypeArgName{};
    MStringView returnErrorTypeName{};
    b8 synthesizeTypeRef = false;
    b8 isMutating = false;
    b8 returnsReference = false;
    ParamPassingMode::Enum returnRefMode = ParamPassingMode::None;
    ParamPassingMode::Enum returnTypeArgRefMode = ParamPassingMode::None;
    b8 allowsCppUnwind = false;
    b8 returnsFirstTypeArg = false;
    b8 returnsReceiverType = false;
    b8 isShaderOnly = false;
    u32 retainedArgMask = 0u;
};

struct BuiltinReceiverSignatureInfo{
    MStringView receiverTypeName{};
    MStringView methodName{};
    Array<BuiltinFunctionArgRule::Enum, 9> argRules{};
    u8 arity = 0u;
    u8 minArity = 0u;
    u32 retainedArgMask = 0u;
    u32 cppConstReferenceMask = 0u;
    b8 allowsCppUnwind = false;


    [[nodiscard]] b8 acceptsArgCount(const usize count)const noexcept{ return minArity <= count && count <= arity; }
};

struct BuiltinVisitorRuleInfo{
    static inline constexpr u8 s_MaxParams = 8u;
    BuiltinFunctionArgRule::Enum rule = BuiltinFunctionArgRule::Any;
    Array<MStringView, s_MaxParams> paramTypes{};
    Array<b8, s_MaxParams> paramMutable{};
    u8 paramCount = 0u;
};

struct BuiltinFieldInfo{
    MStringView receiverTypeName{};
    MStringView fieldName{};
    MStringView fieldTypeName{};
    MStringView elemTypeName{};
    const Expr* countExpr = nullptr;
};

struct BuiltinFunctionArgRuleInfo{
    BuiltinFunctionArgRule::Enum rule = BuiltinFunctionArgRule::Any;
    MStringView expectedParamType{};
    MStringView requiredExactType{};
    MStringView errorMessage{};
    b8 isMut = false;
    b8 requiresStringLike = false;
    b8 requiresIntegerScalar = false;
    b8 requiresUnsignedIntegerScalar = false;
};

namespace SlangBuiltinCallKind{
    enum Enum : u8{
        Unsupported = 0u,
        DirectRename,
        LaneScalar,
        IsFinite,
        IsNaN,
        IsInf,
        Cross,
        LaneVectorPass,
        Mul,
        MatrixInverse,
        MatrixDeterminantVec,
        DivideUp,
        AlignUp,
        MatrixIdentity,
        FloorLog2,
        LowestSetBit,
        CountTrailingZeros,
        CountSetBits,
    };
};

struct BuiltinNumericInfo{
    SlangBuiltinCallKind::Enum kind = SlangBuiltinCallKind::Unsupported;
    MStringView slangName{};
    MStringView floatIntrinsicPrefix{};
    MStringView doubleIntrinsicPrefix{};
    MStringView laneIntrinsicSuffix{};
    u32 maxLanes = 4u;
    b8 supportsGpuDouble = true;
};

struct BuiltinFunctionInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView returnTypeName{};
    MStringView returnTypeArgName{};
    MStringView returnNestedTypeArgName{};
    MStringView returnErrorTypeName{};
    MStringView requiredHeader{};
    usize minArity = 0u;
    usize arity = 0u;
    BuiltinFunctionReturnRule::Enum returnRule = BuiltinFunctionReturnRule::FixedType;
    b8 prependsScratchArena = false;
    b8 isVariadic = false;
    b8 wrapsFormatArgs = false;
    b8 requiresExplicitTypeArg = false;
    b8 returnsBorrowedView = false;
    b8 rejectsSimdStorage = false;
    b8 returnsReference = false;
    b8 allowsCppUnwind = false;
    Array<BuiltinFunctionArgRule::Enum, 20> argRules{};
    u32 retainedArgMask = 0u;
    u32 explicitTypeParamMask = 0u;
    u32 byteViewArgMask = 0u;
    u32 platformLiteralArgMask = 0u;
    b8 isResolvedExtern = false;
    b8 isShaderOnly = false;
    b8 isShaderVarExpr = false;
    BuiltinScalarPromotion::Enum scalarPromotion = BuiltinScalarPromotion::None;
    BuiltinNumericInfo numeric{};
};

struct BuiltinGlobalConstantInfo{
    MStringView adhdName{};
    MStringView cppExportName{};
    MStringView adhdTypeName{};
    MStringView requiredHeader{};
    b8 isShaderOnly = false;
};

struct BuiltinFormatArgWrapInfo{
    u8 wrapKindId = 0u;
    b8 wrapInDiagnosticFormat = false;
    MStringView cppPrefix{};
    MStringView cppSuffix{};
};

struct BuiltinContainerArgConstraintInfo{
    BuiltinFunctionArgRule::Enum rule = BuiltinFunctionArgRule::Any;
    MStringView elementTypeName{};
    usize templateArgCount = 0u;
    b8 isExactElementCheck = false;
    b8 checksContiguousSequence = false;
    u64 expectedCount = 0u;
};

struct BuiltinSpecialFunctionInfo{
    MStringView adhdName{};
    SpecialFunctionKind::Enum kind = SpecialFunctionKind::None;
};

struct BuiltinSimdLaneZeroRuleInfo{
    MStringView adhdName{};
    SimdLaneZeroRuleKind::Enum ruleKind = SimdLaneZeroRuleKind::None;
};

struct BuiltinSpecialMethodInfo{
    MStringView methodName{};
    SpecialMethodKind::Enum kind = SpecialMethodKind::None;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 IsFieldReflected(const FieldDecl& field)noexcept{
    return !field.isTransient && (field.access == AccessSpecifier::Public || field.isReflect);
}

[[nodiscard]] constexpr b8 IsMethodReflected(const MethodDecl& method)noexcept{
    return !method.isConstructor && !method.isDestructor && (method.access == AccessSpecifier::Public || method.isReflect);
}

[[nodiscard]] constexpr b8 IsEnumEntryReflected(const EnumEntry& entry)noexcept{
    return KeywordSemantics::IsEnumSentryReflected(entry.name);
}

[[nodiscard]] MStringView BuiltinPreludeLoadError()noexcept;
[[nodiscard]] const BuiltinObjectTypeInfo* FindStaticBuiltinObjectType(MStringView name)noexcept;
[[nodiscard]] const BuiltinObjectTypeInfo* FindBuiltinObjectType(MStringView name)noexcept;
[[nodiscard]] const BuiltinEnumInfo* FindBuiltinEnum(MStringView name)noexcept;
[[nodiscard]] b8 HasBuiltinEnumEntry(MStringView enumName, MStringView entryName)noexcept;
[[nodiscard]] b8 IsArenaFirstCtorType(MStringView name)noexcept;
[[nodiscard]] b8 OmitsArenaInCtorType(MStringView name)noexcept;
[[nodiscard]] const BuiltinGenericTypeInfo* FindBuiltinGenericType(MStringView name)noexcept;

template<typename ObjPred, typename GenericPred>
[[nodiscard]] inline b8 MatchObjectOrGenericType(const MStringView name, ObjPred&& objPred, GenericPred&& genericPred)noexcept{
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(name))
        return objPred(*objInfo);
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name))
        return genericPred(*genericInfo);
    return false;
}
[[nodiscard]] b8 FindBuiltinBinaryHashMemberSuffix(MStringView name, MStringView& outMemberSuffix)noexcept;
[[nodiscard]] const BuiltinNwbValueTypeInfo* FindBuiltinNwbValueType(MStringView name)noexcept;
[[nodiscard]] const BuiltinUnalignedVectorInfo* FindBuiltinUnalignedVectorType(MStringView name)noexcept;
[[nodiscard]] MStringView SelectResultType(MStringView condition, MStringView whenTrue, MStringView whenFalse)noexcept;
[[nodiscard]] const BuiltinSimdVectorInfo* FindBuiltinSimdVectorType(MStringView name)noexcept;
[[nodiscard]] const BuiltinSimdMatrixInfo* FindBuiltinSimdMatrixType(MStringView name)noexcept;
[[nodiscard]] b8 IsValidBuiltinVectorOrMatrixCtorArity(MStringView baseTypeName, usize argCount)noexcept;
[[nodiscard]] b8 FindBuiltinFixedLayout(MStringView name, usize& outSize, usize& outAlign)noexcept;
[[nodiscard]] const BuiltinMemberMethodInfo* FindBuiltinMemberMethod(MStringView name)noexcept;
struct GpuOperationSupport{
    b8 host;
    b8 cpuRunner;
    b8 registered;
};

[[nodiscard]] GpuOperationSupport GpuReceiverSupport(MStringView receiver, MStringView method)noexcept;
[[nodiscard]] GpuOperationSupport GpuBuiltinSupport(const BuiltinFunctionInfo& info, MStringView name)noexcept;

[[nodiscard]] const BuiltinReceiverMethodInfo* FindBuiltinReceiverMethod(MStringView receiverTypeName, MStringView methodName)noexcept;
[[nodiscard]] const BuiltinReceiverSignatureInfo* FindBuiltinReceiverSignature(MStringView receiverTypeName, MStringView methodName)noexcept;
[[nodiscard]] const BuiltinReceiverSignatureInfo* FindBuiltinReceiverSignature(MStringView receiverTypeName, MStringView methodName, usize argCount)noexcept;
[[nodiscard]] const ClassDecl* FindBuiltinPolymorphicInterfaceDecl(MStringView adhdName)noexcept;
void MaterializeBuiltinSlangStructs(MetaArena& arena, TranslationUnit& unit);
[[nodiscard]] b8 IsGpuPortableBuiltinOrScalarType(MStringView baseName)noexcept;

template<typename UnwrapTypeFn, typename ResolveBaseNameFn, typename IsKnownPortableTypeFn, typename FindPortableClassFn>
[[nodiscard]] constexpr b8 IsTypeGpuPortableWith(
    const TypeRef* const tr,
    UnwrapTypeFn&& unwrapType,
    ResolveBaseNameFn&& resolveBaseName,
    IsKnownPortableTypeFn&& isKnownPortableType,
    FindPortableClassFn&& findPortableClass,
    const u32 depth = 0u
)noexcept{
    if(!tr || depth > 16u || tr->isAuto || tr->isFuncType || tr->refMode != ParamPassingMode::None)
        return false;
    const TypeRef* const eff = unwrapType(tr);
    if(!eff || eff->refMode != ParamPassingMode::None || eff->isFuncType)
        return false;
    const MStringView baseName = resolveBaseName(eff->name);
    if(IsGpuPortableBuiltinOrScalarType(baseName))
        return true;
    if(baseName == "Array" && eff->templateArgs.size() >= 2u && eff->templateArgs[0].type && eff->templateArgs[1].constantExpr)
        return IsTypeGpuPortableWith(eff->templateArgs[0].type, unwrapType, resolveBaseName, isKnownPortableType, findPortableClass, depth + 1u);
    if(isKnownPortableType(baseName))
        return true;
    if(const ClassDecl* const nested = findPortableClass(baseName)){
        if(nested->fields.empty())
            return false;
        for(const FieldDecl* nf : nested->fields){
            if(!nf || nf->isStatic || !IsTypeGpuPortableWith(nf->type, unwrapType, resolveBaseName, isKnownPortableType, findPortableClass, depth + 1u))
                return false;
        }
        return true;
    }
    return false;
}
[[nodiscard]] const BuiltinFieldInfo* FindBuiltinField(MStringView receiverTypeName, MStringView fieldName)noexcept;
[[nodiscard]] const BuiltinFunctionArgRuleInfo* FindBuiltinFunctionArgRule(BuiltinFunctionArgRule::Enum rule)noexcept;
[[nodiscard]] const BuiltinVisitorRuleInfo* FindBuiltinVisitorRule(BuiltinFunctionArgRule::Enum rule)noexcept;
[[nodiscard]] const BuiltinFunctionInfo* FindBuiltinFunction(MStringView name)noexcept;
[[nodiscard]] const BuiltinNumericInfo& FindBuiltinNumericInfo(MStringView name)noexcept;
[[nodiscard]] const BuiltinFunctionInfo* FindBuiltinScopedFunction(MStringView scopeTypeName, MStringView memberName)noexcept;
[[nodiscard]] const BuiltinGlobalConstantInfo* FindBuiltinGlobalConstant(MStringView name)noexcept;
[[nodiscard]] const BuiltinGlobalConstantInfo* FindBuiltinScopedConstant(MStringView scopeTypeName, MStringView memberName)noexcept;
[[nodiscard]] const RegistrationBinding* FindBuiltinRegistration(MStringView name)noexcept;
[[nodiscard]] b8 IsShaderOnlyBuiltinType(MStringView name)noexcept;
[[nodiscard]] MStringView FindShaderBuiltinTypeSlangName(MStringView adhdName)noexcept;
[[nodiscard]] MStringView FindShaderBuiltinFunctionSlangName(MStringView adhdName)noexcept;
[[nodiscard]] b8 IsShaderBuiltinVarExpr(MStringView adhdName)noexcept;
[[nodiscard]] b8 IsBorrowViewType(MStringView name)noexcept;
[[nodiscard]] b8 IsNonSerializableBuiltinType(MStringView name)noexcept;
[[nodiscard]] b8 IsSingleValueCtorBuiltinType(MStringView name)noexcept;
[[nodiscard]] b8 NeedsBraceDefaultFieldInit(MStringView name)noexcept;
[[nodiscard]] b8 IsStringLikeType(MStringView name)noexcept;
[[nodiscard]] b8 IsOwningStringType(MStringView name)noexcept;
[[nodiscard]] b8 HasMutableStringElements(MStringView name)noexcept;
[[nodiscard]] b8 IsStringByteAccessorMethod(MStringView receiverTypeName, MStringView methodName)noexcept;
[[nodiscard]] b8 IsStringReceiverBorrowViewMethod(MStringView receiverTypeName, MStringView methodName)noexcept;
[[nodiscard]] b8 IsBuiltinStringViewBorrowFunction(MStringView name)noexcept;
[[nodiscard]] b8 IsContainerOrWrapperValueAccessMethod(MStringView receiverTypeName, MStringView methodName, b8 includeStrings)noexcept;
[[nodiscard]] b8 IsNwbMapKeyType(MStringView name)noexcept;
[[nodiscard]] b8 IsImplicitlyConvertibleBuiltinType(MStringView fromTypeName, MStringView toTypeName)noexcept;
[[nodiscard]] b8 DoesImplicitConversionPropagateFirstTypeArg(MStringView fromTypeName, MStringView toTypeName)noexcept;

[[nodiscard]] b8 IsNonThreadSafeContainer(MStringView typeName)noexcept;
[[nodiscard]] b8 IsFixedArrayContainerType(MStringView name)noexcept;
[[nodiscard]] const TypeRef* UnwrapArrayElementType(const SymbolTable& symbols, const TypeRef* type)noexcept;
[[nodiscard]] b8 IsOptionalContainerType(MStringView name)noexcept;
[[nodiscard]] b8 IsOptionalOrExpectedGenericType(MStringView name)noexcept;
[[nodiscard]] b8 IsAtomicGenericType(MStringView name)noexcept;
[[nodiscard]] b8 IsAssetHandleType(MStringView name)noexcept;
[[nodiscard]] b8 CheckSwizzlePattern(MStringView text, u32 maxLanes, b8& outIsPattern, b8& outValidLanes)noexcept;

[[nodiscard]] inline u32 SimdMathOperandLanes(const Expr& operand)noexcept{
    if(operand.isSwizzle && operand.text.size() >= 2u)
        return static_cast<u32>(operand.text.size());
    if(operand.kind == ExprKind::Unary && operand.lhs)
        return SimdMathOperandLanes(*operand.lhs);
    if(operand.kind == ExprKind::Binary && operand.lhs && operand.rhs)
        return Min(SimdMathOperandLanes(*operand.lhs), SimdMathOperandLanes(*operand.rhs));
    return 4u;
}

[[nodiscard]] inline u32 SimdMathCallLanes(const Expr& call)noexcept{
    const u32 lhs = !call.arguments.empty() && call.arguments[0] ? SimdMathOperandLanes(*call.arguments[0]) : 4u;
    const u32 rhs = call.arguments.size() >= 2u && call.arguments[1] ? SimdMathOperandLanes(*call.arguments[1]) : 4u;
    if(call.lhs && call.lhs->text == "Cross")
        return lhs == 2u && rhs == 2u ? 2u : 3u;
    return Min(lhs, rhs);
}

[[nodiscard]] b8 IsVoidTypeRef(const TypeRef* ref)noexcept;

[[nodiscard]] i32 ScoreCallableParams(const SymbolTable& symbols, Span<const ParamDecl> params, Span<const MStringView> argTypeNames, Span<const u8> argIsMut)noexcept;

[[nodiscard]] b8 IsReflectedLinearContainerType(MStringView baseName)noexcept;
[[nodiscard]] b8 IsReflectedMapContainerType(MStringView baseName)noexcept;
[[nodiscard]] b8 IsNonCopyableBaseInterfaceName(MStringView name)noexcept;
[[nodiscard]] b8 IsMoveOnlyBaseInterfaceName(MStringView name)noexcept;
[[nodiscard]] MStringView FindNonCopyableBaseInterfaceCppName(MStringView name)noexcept;
[[nodiscard]] b8 IsMoveOnlyTypeName(MStringView name)noexcept;
[[nodiscard]] b8 HasBuiltinSimdRegisterField(MStringView typeName)noexcept;
[[nodiscard]] b8 IsOverAlignedBuiltinType(MStringView typeName)noexcept;
[[nodiscard]] b8 IsStringBorrowViewType(MStringView name)noexcept;
[[nodiscard]] b8 AllowsInterfaceTypeArg(MStringView name)noexcept;
[[nodiscard]] b8 IsSmartPointerDerefType(MStringView name)noexcept;
[[nodiscard]] b8 IsLiteralConstObjectType(MStringView name)noexcept;
[[nodiscard]] const BuiltinFormatArgWrapInfo* FindFormatArgWrapInfo(u8 wrapKindId)noexcept;
[[nodiscard]] MStringView FindFloatSimdRegisterTypeName(b8 isDouble)noexcept;
[[nodiscard]] MStringView FindIntSimdStorageVectorTypeName(b8 isDouble, b8 isSigned)noexcept;
[[nodiscard]] const BuiltinContainerArgConstraintInfo* FindContainerArgConstraint(BuiltinFunctionArgRule::Enum rule)noexcept;
[[nodiscard]] SpecialFunctionKind::Enum FindSpecialFunctionKind(MStringView name)noexcept;
[[nodiscard]] SimdLaneZeroRuleKind::Enum FindSimdLaneZeroRule(MStringView name)noexcept;
[[nodiscard]] SpecialMethodKind::Enum FindSpecialMethodSemantics(MStringView methodName)noexcept;

template<typename ResolveTypeFn, typename ParseCountFn>
[[nodiscard]] b8 ResolveInlineGenericLayout(
    const BuiltinGenericTypeInfo& genericInfo,
    const TypeRef& type,
    const u32 depth,
    const ResolveTypeFn& resolveType,
    const ParseCountFn& parseCount,
    usize& outSize,
    usize& outAlign
)noexcept{
    switch(genericInfo.inlineLayoutKind){
    case InlineLayoutKind::Atomic:{
        if(!type.templateArgs.empty() && type.templateArgs[0].type){
            resolveType(*type.templateArgs[0].type, depth + 1u, outSize, outAlign);
            return true;
        }
        outSize = 8u;
        outAlign = 8u;
        return true;
    }
    case InlineLayoutKind::Optional:{
        if(!type.templateArgs.empty() && type.templateArgs[0].type){
            usize innerSize = 8u;
            usize innerAlign = 8u;
            resolveType(*type.templateArgs[0].type, depth + 1u, innerSize, innerAlign);
            outAlign = innerAlign;
            outSize = ::AlignUp(innerSize + 1u, innerAlign);
            return true;
        }
        outSize = 16u;
        outAlign = 8u;
        return true;
    }
    case InlineLayoutKind::Expected:{
        if(!type.templateArgs.empty() && type.templateArgs[0].type){
            usize valSize = 8u;
            usize valAlign = 8u;
            usize errSize = 1u;
            usize errAlign = 1u;
            resolveType(*type.templateArgs[0].type, depth + 1u, valSize, valAlign);
            if(type.templateArgs.size() >= 2u && type.templateArgs[1].type)
                resolveType(*type.templateArgs[1].type, depth + 1u, errSize, errAlign);
            outAlign = valAlign > errAlign ? valAlign : errAlign;
            const usize payloadSize = valSize > errSize ? valSize : errSize;
            outSize = ::AlignUp(payloadSize + 1u, outAlign);
            return true;
        }
        outSize = 24u;
        outAlign = 8u;
        return true;
    }
    case InlineLayoutKind::Array:
    case InlineLayoutKind::FixedVector:{
        usize elemSize = 4u;
        usize elemAlign = 4u;
        usize count = 1u;
        if(!type.templateArgs.empty() && type.templateArgs[0].type)
            resolveType(*type.templateArgs[0].type, depth + 1u, elemSize, elemAlign);
        if(type.templateArgs.size() >= 2u)
            count = parseCount(type.templateArgs[1]);
        if(genericInfo.inlineLayoutKind == InlineLayoutKind::Array){
            outSize = elemSize * count;
            outAlign = elemAlign;
        }
        else{
            outAlign = elemAlign > 4u ? elemAlign : 4u;
            outSize = ::AlignUp(elemSize * count + 4u, outAlign);
        }
        return true;
    }
    case InlineLayoutKind::None:
        break;
    }
    return false;
}

template<typename ResolveFieldFn>
void ComputeSequentialExternClassLayout(
    const ClassDecl& classDecl,
    const b8 hasVtablePointer,
    const ResolveFieldFn& resolveField,
    usize& outSize,
    usize& outAlign
)noexcept{
    usize offset = hasVtablePointer ? 8u : 0u;
    usize maxAlign = offset > 0u ? 8u : 1u;
    b8 hasField = false;
    for(FieldDecl* field : classDecl.fields){
        if(!field || !field->type || field->isStatic)
            continue;
        hasField = true;
        usize fieldSize = 8u;
        usize fieldAlign = 8u;
        resolveField(*field->type, fieldSize, fieldAlign);
        field->resolvedSize = fieldSize;
        field->resolvedAlign = fieldAlign;
        if(fieldAlign > maxAlign)
            maxAlign = fieldAlign;
        offset = ::AlignUp(offset, fieldAlign);
        field->resolvedOffset = offset;
        offset += fieldSize;
    }
    if(hasField){
        outAlign = maxAlign;
        outSize = offset == 0u ? 8u : ::AlignUp(offset, maxAlign);
    }
    else{
        outSize = 8u;
        outAlign = 8u;
    }
}

template<typename OnMethodFn, typename OnImplicitDefaultFn>
[[nodiscard]] inline b8 VisitNonStaticDefaultCtorClassFields(
    const Span<const FieldDecl* const> fields,
    const SymbolTable& symbols,
    OnMethodFn&& onMethod,
    OnImplicitDefaultFn&& onImplicitDefault
){
    for(const FieldDecl* const field : fields){
        if(!field || field->isStatic || !field->type)
            continue;
        if(symbols.resolveRefMode(field->type) != ParamPassingMode::None)
            continue;
        const TypeRef* const checkType = UnwrapArrayElementType(symbols, field->type);
        if(!checkType)
            continue;
        const MStringView baseFieldType = symbols.resolveBaseTypeName(checkType->name);
        const ClassDecl* const fieldCls = symbols.findClass(baseFieldType);
        if(!fieldCls)
            continue;
        b8 fieldHasUserCtor = false;
        for(const MethodDecl* const method : fieldCls->methods){
            if(!method || !method->isConstructor)
                continue;
            fieldHasUserCtor = true;
            const b8 matches = field->hasCtorInit
                ? (field->ctorArgs.size() >= method->minArgCount && field->ctorArgs.size() <= method->params.size())
                : (field->defaultExpr != nullptr || method->minArgCount == 0u);
            if(matches && !onMethod(*method))
                return false;
        }
        if(!fieldHasUserCtor && !fieldCls->isExtern && !onImplicitDefault(*fieldCls))
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

