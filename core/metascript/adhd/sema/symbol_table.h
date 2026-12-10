// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"

#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BuiltinReceiverMethodInfo;

struct GpuVariantStageInfo{
    MStringView stageName;
    MStringView selectorMethodName;
    MVector<const EnumDecl*> sortedAxisEnums;
    b8 overflow = false;

    explicit GpuVariantStageInfo(MetaArena& arena)noexcept
        : sortedAxisEnums(arena)
    {}
};

struct GpuVariantAxisEntry{
    MStringView defineName;
    MStringView enumName;
    EnumDecl* enumDecl = nullptr;
};

struct GpuVariantTargetInfo{
    MStringView targetName;
    MStringView cppStructQualName;
    MStringView cppNamespace;
    MStringView requiredHeader;
    const ClassDecl* pipeline = nullptr;
    const MethodDecl* kernel = nullptr;
    MVector<GpuVariantAxisEntry> axisEntries;
    MVector<const EnumDecl*> sortedAxisEnums;
    MVector<GpuVariantStageInfo> stages;
    b8 overflow = false;

    explicit GpuVariantTargetInfo(MetaArena& arena)noexcept
        : axisEntries(arena)
        , sortedAxisEnums(arena)
        , stages(arena)
    {}
};

struct GpuVariantEnumOwner{
    const ClassDecl* pipeline = nullptr;
    const MethodDecl* kernel = nullptr;
};


class SymbolTable final{
public:
    [[nodiscard]] static b8 IsArenaBackedContainer(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdRegisterVectorType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdRegisterMatrixType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdRegisterType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdStorageVectorType(MStringView typeName, u32& outLanes)noexcept;
    [[nodiscard]] static b8 IsSimdStorageMatrixType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdStorageType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdVectorType(MStringView typeName, u32& outLanes)noexcept;
    [[nodiscard]] static b8 IsUnalignedVectorType(MStringView typeName, u32& outLanes)noexcept;
    [[nodiscard]] static b8 IsUnalignedVectorType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdMatrixType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdOrUnalignedStorageType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsSimdStorageOrUnalignedVectorType(MStringView typeName, u32& outLanes)noexcept;
    [[nodiscard]] static b8 IsStringSwitchType(MStringView typeName)noexcept;
    [[nodiscard]] static b8 IsShaderEntrypoint(const MethodDecl& method)noexcept;
    [[nodiscard]] static b8 IsValidShaderStageName(MStringView stage)noexcept;
    [[nodiscard]] static constexpr b8 StageSupportsThreadGroupSemantics(const MStringView stage)noexcept{
        return stage == "compute" || stage == "mesh" || stage == "amplification";
    }
    [[nodiscard]] static b8 IsShaderWritableResourceType(MStringView baseTypeName, const TypeRef* typeRef = nullptr)noexcept;
    [[nodiscard]] static b8 IsShaderOpaqueHandleType(MStringView baseTypeName)noexcept;
    [[nodiscard]] ShaderGlobalDecl* findShaderGlobal(MStringView name)const noexcept;
    [[nodiscard]] static const FieldDecl* FindClassField(const ClassDecl& classDecl, MStringView name)noexcept;
    [[nodiscard]] b8 canAccessMember(const ClassDecl& receiver, const ClassDecl* caller, const ClassDecl* declaringClass, AccessSpecifier::Enum access)const noexcept;
    [[nodiscard]] b8 canAccessPrivateMembers(const ClassDecl& target, const ClassDecl* caller)const noexcept;
    [[nodiscard]] static b8 HasCustomAssignOperator(const ClassDecl& classDecl)noexcept;


public:
    explicit SymbolTable(MetaArena& arena, TranslationUnit& unit)noexcept
        : m_arena(arena)
        , m_unit(unit)
        , m_typeMap(arena)
        , m_globalConstantMap(arena)
        , m_shaderGlobalMap(arena)
        , m_freeFunctions(arena)
        , m_freeFunctionHead(arena)
        , m_freeFunctionNext(arena)
        , m_indexedClasses(arena)
        , m_classMethods(arena)
        , m_classMethodHead(arena)
        , m_classMethodNext(arena)
        , m_gpuVariantTargets(arena)
        , m_gpuVariantTargetMap(arena)
        , m_gpuVariantEnumOwners(arena)
    {}


public:
    [[nodiscard]] MetaArena& arena()const noexcept{ return m_arena; }
    [[nodiscard]] const TranslationUnit& translationUnit()const noexcept{ return m_unit; }
    [[nodiscard]] b8 build(TranslationUnit& unit, MVector<ParseError>& errors);
    void registerFreeFunction(MethodDecl* fn);

    [[nodiscard]] EnumDecl* findEnum(MStringView name)const noexcept;
    [[nodiscard]] InterfaceDecl* findInterface(MStringView name)const noexcept;
    [[nodiscard]] ClassDecl* findClass(MStringView name)const noexcept;
    [[nodiscard]] TypeAliasDecl* findTypeAlias(MStringView name)const noexcept;
    [[nodiscard]] MethodDecl* findFreeFunction(MStringView name, const usize* preferredArgCount = nullptr, Span<const MStringView> argTypeNames = {}, Span<const u8> argIsMut = {})const noexcept;
    void collectFreeFunctionOverloads(MStringView name, MVector<MethodDecl*>& outMethods)const;
    [[nodiscard]] MethodDecl* findUniqueFreeFunction(MStringView name, b8& outAmbiguous)const noexcept;
    [[nodiscard]] Stmt* findGlobalConstant(MStringView name)const noexcept;
    [[nodiscard]] b8 hasMultipleFreeFunctions(MStringView name)const noexcept;
    [[nodiscard]] b8 hasMultipleClassMethods(const ClassDecl& classDecl, MStringView name, b8 staticOnly = false)const noexcept;
    [[nodiscard]] b8 hasMultipleInterfaceMethods(const TypeRef& ifaceType, MStringView methodName, u32 depth = 0u)const noexcept;

    [[nodiscard]] MethodDecl* findClassMethod(
        const ClassDecl& classDecl,
        MStringView name,
        const usize* preferredArgCount = nullptr,
        b8 preferConst = false,
        b8 requirePublic = false,
        Span<const MStringView> argTypeNames = {},
        Span<const u8> argIsMut = {},
        b8 staticOnly = false
    )const noexcept;
    [[nodiscard]] MethodDecl* findClassOperator(
        const ClassDecl& classDecl,
        MStringView opName,
        const usize* preferredArgCount = nullptr,
        b8 preferConst = false,
        b8 requirePublic = false,
        Span<const MStringView> argTypeNames = {},
        Span<const u8> argIsMut = {}
    )const noexcept;
    [[nodiscard]] MethodDecl* findClassConstructor(const ClassDecl& classDecl, usize argCount, b8 requirePublic = false, Span<const MStringView> argTypeNames = {}, Span<const u8> argIsMut = {})const noexcept;
    [[nodiscard]] MethodDecl* findInterfaceMethod(const TypeRef& ifaceType, MStringView methodName, const usize* preferredArgCount = nullptr, u32 depth = 0u, Span<const MStringView> argTypeNames = {}, Span<const u8> argIsMut = {})const noexcept;
    void collectAllInterfaceMethods(const TypeRef& ifaceType, u32 depth, MVector<MethodDecl*>& outMethods)const;
    void collectAllInterfaceMethods(const TypeRef& ifaceType, MVector<MethodDecl*>& outMethods)const{ collectAllInterfaceMethods(ifaceType, 0u, outMethods); }

    [[nodiscard]] const TypeRef* substituteTypeParams(const TypeRef& origType, Span<const TemplateParamDecl> templateParams, Span<const TypeArg> templateArgs)const;
    [[nodiscard]] const TypeRef* substituteTypeParams(const TypeRef* origType, Span<const TemplateParamDecl> templateParams, const TypeRef* instanceTypeRef)const;
    [[nodiscard]] const TypeRef* unwrapTypeAlias(const TypeRef* type)const noexcept;
    [[nodiscard]] ParamPassingMode::Enum resolveRefMode(const TypeRef* type)const noexcept;
    [[nodiscard]] MStringView resolveBaseTypeName(MStringView typeName)const noexcept;
    [[nodiscard]] b8 isSelfDefaultedType(MStringView typeName, const ClassDecl* callerClass = nullptr)const noexcept;
    [[nodiscard]] b8 isSmallValueType(MStringView typeName)const noexcept;
    [[nodiscard]] b8 isBorrowViewType(MStringView typeName)const noexcept;
    [[nodiscard]] b8 isMutableGenericBorrowView(const TypeRef* type)const noexcept;
    [[nodiscard]] b8 isNonThreadSafeContainer(MStringView typeName)const noexcept;
    [[nodiscard]] MStringView findTypeNamespace(MStringView name)const noexcept;
    [[nodiscard]] b8 hasTypeSymbol(MStringView name)const noexcept;
    [[nodiscard]] b8 isEnumType(MStringView name)const noexcept;
    [[nodiscard]] b8 isInterfaceOrAbstractType(MStringView name)const noexcept;
    [[nodiscard]] b8 isAbstractBuiltinType(MStringView name)const noexcept;
    [[nodiscard]] b8 isPolymorphicBaseBuiltinType(MStringView name)const noexcept;
    [[nodiscard]] const ClassDecl* findPolymorphicSdkInterface(MStringView baseName)const noexcept;
    [[nodiscard]] b8 hasPolymorphicInterface(const ClassDecl& classDecl)const noexcept;
    [[nodiscard]] b8 hasPolymorphicBase(const ClassDecl& classDecl)const noexcept;
    [[nodiscard]] const BuiltinReceiverMethodInfo* findInheritedBuiltinReceiverMethod(const ClassDecl* cls, const InterfaceDecl* iface, MStringView methodName)const noexcept;
    [[nodiscard]] MStringView resolveRoleScopeMemberType(MStringView scopeName, MStringView memberName, b8 allowStaticFields)const noexcept;
    [[nodiscard]] const GpuVariantTargetInfo* findGpuVariantTarget(MStringView targetName)const noexcept;
    [[nodiscard]] EnumDecl* findGpuVariantEnum(MStringView targetName, MStringView axisEnumName)const noexcept;
    [[nodiscard]] const GpuVariantStageInfo* findGpuVariantStage(const GpuVariantTargetInfo& target, MStringView stageOrSelector)const noexcept;
    [[nodiscard]] const GpuVariantEnumOwner* findGpuVariantOwnerForEnum(const EnumDecl* enumDecl)const noexcept;
    [[nodiscard]] MethodDecl* findGpuKernel(MStringView name)const noexcept;
    [[nodiscard]] const GpuTemplateInstantiation* findGpuTemplateInstantiation(MStringView targetName, Span<const TypeArg> args)const noexcept;


private:
    struct TypeSymbolKind{
        enum Enum : u8{
            EnumDeclKind,
            InterfaceDeclKind,
            ClassDeclKind,
            TypeAliasDeclKind,
        };
    };

    struct TypeSymbolEntry{
        TypeSymbolKind::Enum kind = TypeSymbolKind::EnumDeclKind;
        void* decl = nullptr;
        MStringView cppNamespace;
    };

    struct ClassMethodKey{
        const ClassDecl* cls = nullptr;
        MStringView name;

        [[nodiscard]] b8 operator==(const ClassMethodKey& rhs)const noexcept = default;
    };

    struct ClassMethodKeyHash{
        [[nodiscard]] usize operator()(const ClassMethodKey& key)const noexcept{
            usize seed = static_cast<usize>(reinterpret_cast<uintptr_t>(key.cls));
            HashCombineHash(seed, MStringViewHash{}(key.name));
            return seed;
        }
    };

    static constexpr usize s_InvalidCallableIndex = Limit<usize>::s_Max;


private:
    void countInterfaceMethodsUpToTwo(const TypeRef& ifaceType, MStringView methodName, u32 depth, u32& inOutCount)const noexcept;


private:
    MetaArena& m_arena;
    TranslationUnit& m_unit;
    HashMap<MStringView, TypeSymbolEntry, MetaArena, MStringViewHash> m_typeMap;
    HashMap<MStringView, Stmt*, MetaArena, MStringViewHash> m_globalConstantMap;
    HashMap<MStringView, ShaderGlobalDecl*, MetaArena, MStringViewHash> m_shaderGlobalMap;
    MVector<MethodDecl*> m_freeFunctions;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_freeFunctionHead;
    MVector<usize> m_freeFunctionNext;
    HashSet<const ClassDecl*, MetaArena> m_indexedClasses;
    MVector<MethodDecl*> m_classMethods;
    HashMap<ClassMethodKey, usize, MetaArena, ClassMethodKeyHash> m_classMethodHead;
    MVector<usize> m_classMethodNext;
    MVector<GpuVariantTargetInfo> m_gpuVariantTargets;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_gpuVariantTargetMap;
    HashMap<const EnumDecl*, GpuVariantEnumOwner, MetaArena> m_gpuVariantEnumOwners;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

