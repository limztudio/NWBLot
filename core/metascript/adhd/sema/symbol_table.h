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
        b8 isImported = false;
    };

    struct GlobalConstantEntry{
        Stmt* decl = nullptr;
        MStringView cppNamespace;
        b8 isImported = false;
    };

    struct ShaderGlobalEntry{
        ShaderGlobalDecl* decl = nullptr;
        MStringView cppNamespace;
        b8 isImported = false;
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


private:
    static constexpr usize s_InvalidCallableIndex = Limit<usize>::s_Max;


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
    [[nodiscard]] static b8 IsShaderOpaqueHandleType(MStringView baseTypeName)noexcept;
    [[nodiscard]] static b8 NamespaceMatchesSuffix(MStringView declNs, MStringView qualifier)noexcept;
    [[nodiscard]] static MStringView JoinScopeQualifier(Span<const MStringView> segments, b8 hasLeadingScope, MetaArena& arena);
    [[nodiscard]] static b8 TryExtractGpuTargetExpr(const Expr& arg, MStringView& outQualifier, MStringView& outName, MetaArena& arena);
    [[nodiscard]] static const FieldDecl* FindClassField(const ClassDecl& classDecl, MStringView name)noexcept;
    [[nodiscard]] static b8 HasCustomAssignOperator(const ClassDecl& classDecl)noexcept;


public:
    explicit SymbolTable(MetaArena& arena, TranslationUnit& unit)noexcept
        : m_arena(arena)
        , m_unit(unit)
        , m_typeEntries(arena)
        , m_typeHead(arena)
        , m_typeNext(arena)
        , m_globalConstantEntries(arena)
        , m_globalConstantHead(arena)
        , m_globalConstantNext(arena)
        , m_shaderGlobalEntries(arena)
        , m_shaderGlobalHead(arena)
        , m_shaderGlobalNext(arena)
        , m_freeFunctions(arena)
        , m_freeFunctionHead(arena)
        , m_freeFunctionNext(arena)
        , m_indexedClasses(arena)
        , m_classMethods(arena)
        , m_classMethodHead(arena)
        , m_classMethodNext(arena)
        , m_gpuVariantTargets(arena)
        , m_gpuVariantTargetMap(arena)
        , m_gpuVariantTargetNext(arena)
        , m_gpuVariantEnumOwners(arena)
    {}


public:
    [[nodiscard]] ShaderGlobalDecl* findShaderGlobal(MStringView name)const noexcept;
    [[nodiscard]] ShaderGlobalDecl* findShaderGlobalQualified(MStringView qualifier, MStringView name, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] b8 canAccessMember(const ClassDecl& receiver, const ClassDecl* caller, const ClassDecl* declaringClass, AccessSpecifier::Enum access)const noexcept;
    [[nodiscard]] b8 canAccessPrivateMembers(const ClassDecl& target, const ClassDecl* caller)const noexcept;


public:
    [[nodiscard]] MetaArena& arena()const noexcept{ return m_arena; }
    [[nodiscard]] const TranslationUnit& translationUnit()const noexcept{ return m_unit; }
    [[nodiscard]] b8 build(TranslationUnit& unit, MVector<ParseError>& errors, b8 synthesizeMaterialHostTypes = false);
    void registerFreeFunction(MethodDecl* fn);

    [[nodiscard]] EnumDecl* findEnum(MStringView name)const noexcept;
    [[nodiscard]] EnumDecl* findEnumQualified(MStringView qualifier, MStringView name, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] InterfaceDecl* findInterface(MStringView name)const noexcept;
    [[nodiscard]] ClassDecl* findClass(MStringView name)const noexcept;
    [[nodiscard]] ClassDecl* findClassQualified(MStringView qualifier, MStringView name, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] ClassDecl* findClassForTypeRef(const TypeRef& typeRef)const noexcept;
    [[nodiscard]] TypeAliasDecl* findTypeAlias(MStringView name)const noexcept;
    [[nodiscard]] MethodDecl* findFreeFunction(MStringView name, const usize* preferredArgCount = nullptr, Span<const MStringView> argTypeNames = {}, Span<const u8> argIsMut = {})const noexcept;
    void collectFreeFunctionOverloads(MStringView name, MVector<MethodDecl*>& outMethods)const;
    [[nodiscard]] MethodDecl* findUniqueFreeFunction(MStringView name, b8& outAmbiguous)const noexcept;
    [[nodiscard]] const TypeRef* classConstructorType(const Expr& call)const;
    [[nodiscard]] const Stmt* findGlobalConstantRef(const Expr& expr)const noexcept;
    [[nodiscard]] Stmt* findGlobalConstant(MStringView name)const noexcept;
    [[nodiscard]] Stmt* findGlobalConstantQualified(MStringView qualifier, MStringView name, b8* outAmbiguous = nullptr)const noexcept;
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
    [[nodiscard]] b8 isSelfDefaultedType(const TypeRef& typeRef, const ClassDecl* callerClass = nullptr)const noexcept;
    [[nodiscard]] b8 isSmallValueType(MStringView typeName)const noexcept;
    [[nodiscard]] b8 isBorrowViewType(MStringView typeName)const noexcept;
    [[nodiscard]] b8 isMutableGenericBorrowView(const TypeRef* type)const noexcept;
    [[nodiscard]] b8 isNonThreadSafeContainer(MStringView typeName)const noexcept;
    [[nodiscard]] MStringView findTypeNamespace(MStringView name)const noexcept;
    [[nodiscard]] MStringView unitCppNamespace()const noexcept{ return m_unit.cppNamespace; }
    [[nodiscard]] const TranslationUnit& unit()const noexcept{ return m_unit; }
    [[nodiscard]] b8 isMacroCustomizedSourceFile(const MStringView file)const noexcept{
        if(file.empty())
            return false;
        for(const MString& customized : m_unit.macroCustomizedAdhdFiles){
            if(MStringView(customized.data(), customized.size()) == file)
                return true;
        }
        return false;
    }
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
    [[nodiscard]] const GpuVariantTargetInfo* findGpuVariantTargetQualified(MStringView qualifier, MStringView targetName, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] EnumDecl* findGpuVariantEnum(MStringView targetName, MStringView axisEnumName)const noexcept;
    [[nodiscard]] EnumDecl* findGpuVariantEnumQualified(MStringView qualifier, MStringView targetName, MStringView axisEnumName, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] const GpuVariantStageInfo* findGpuVariantStage(const GpuVariantTargetInfo& target, MStringView stageOrSelector)const noexcept;
    [[nodiscard]] const GpuVariantEnumOwner* findGpuVariantOwnerForEnum(const EnumDecl* enumDecl)const noexcept;
    [[nodiscard]] MethodDecl* findGpuKernelQualified(MStringView qualifier, MStringView name, b8* outAmbiguous = nullptr)const noexcept;
    [[nodiscard]] const GpuTemplateInstantiation* findGpuTemplateInstantiationQualified(MStringView qualifier, MStringView targetName, Span<const TypeArg> args)const noexcept;
    void registerGpuSpecConstantsClass(
        MStringView targetName,
        MStringView cppStructSimpleName,
        MStringView cppNamespace,
        b8 isImported,
        MStringView requiredHeader,
        Span<const Stmt* const> specConsts,
        Span<const TemplateParamDecl> templateParams = {}
    );


private:
    void countInterfaceMethodsUpToTwo(const TypeRef& ifaceType, MStringView methodName, u32 depth, u32& inOutCount)const noexcept;
    [[nodiscard]] const TypeSymbolEntry* findTypeEntry(MStringView qualifier, MStringView name, const TypeSymbolKind::Enum* requiredKind = nullptr, b8* outAmbiguous = nullptr)const noexcept;


private:
    MetaArena& m_arena;
    TranslationUnit& m_unit;
    MVector<TypeSymbolEntry> m_typeEntries;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_typeHead;
    MVector<usize> m_typeNext;
    MVector<GlobalConstantEntry> m_globalConstantEntries;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_globalConstantHead;
    MVector<usize> m_globalConstantNext;
    MVector<ShaderGlobalEntry> m_shaderGlobalEntries;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_shaderGlobalHead;
    MVector<usize> m_shaderGlobalNext;
    MVector<MethodDecl*> m_freeFunctions;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_freeFunctionHead;
    MVector<usize> m_freeFunctionNext;
    HashSet<const ClassDecl*, MetaArena> m_indexedClasses;
    MVector<MethodDecl*> m_classMethods;
    HashMap<ClassMethodKey, usize, MetaArena, ClassMethodKeyHash> m_classMethodHead;
    MVector<usize> m_classMethodNext;
    MVector<GpuVariantTargetInfo> m_gpuVariantTargets;
    HashMap<MStringView, usize, MetaArena, MStringViewHash> m_gpuVariantTargetMap;
    MVector<usize> m_gpuVariantTargetNext;
    HashMap<const EnumDecl*, GpuVariantEnumOwner, MetaArena> m_gpuVariantEnumOwners;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

