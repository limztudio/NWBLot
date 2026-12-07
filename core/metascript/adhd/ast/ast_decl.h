// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_stmt.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ArenaCtorMode{
    enum Enum : u8{
        Default = 0u,
        First = 1u,
        Omit = 2u,
    };
};

struct EnumEntry{
    MStringView name;
    Expr* valueExpr = nullptr;
    SourceSpan span;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 IsDeclCppExtern(
    const b8 isExtern,
    const b8 isSlangExtern,
    const MStringView cppRequiredHeader,
    const MStringView cppExportName,
    const b8 hasCppExternParent = false
)noexcept{
    return isExtern && (!isSlangExtern || !cppRequiredHeader.empty() || !cppExportName.empty() || hasCppExternParent);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct EnumDecl{
    MStringView name;
    MStringView sizeTypeName;
    MVector<EnumEntry> entries;
    SourceSpan span;
    usize underlyingSize = 1u;
    usize underlyingAlign = 1u;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isFlag = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isDirectCppEnum = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit EnumDecl(MetaArena& arena)noexcept
        : entries(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct TypeAliasDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    TypeRef* aliasedType = nullptr;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit TypeAliasDecl(MetaArena& arena)noexcept
        : templateParams(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassDecl;

struct FieldDecl{
    const ClassDecl* declaringClass = nullptr;
    AccessSpecifier::Enum access = AccessSpecifier::None;
    TypeRef* type = nullptr;
    MStringView name;
    Expr* defaultExpr = nullptr;
    MVector<Expr*> ctorArgs;
    SourceSpan span;
    MStringView shaderSemantic;
    MStringView vkLocationText;
    usize resolvedSize = 0u;
    usize resolvedAlign = 1u;
    usize resolvedOffset = 0u;
    usize originalIndex = 0u;
    u8 shaderInterpolationMask = 0u;
    b8 hasVkLocation = false;
    b8 isRowMajor = false;
    b8 isGloballyCoherent = false;
    b8 hasCtorInit = false;
    b8 usesClassArena = false;
    b8 arenaFirstDefaultInit = false;
    b8 isTransient = false;
    b8 isReflect = false;
    b8 isStatic = false;


public:
    explicit FieldDecl(MetaArena& arena)noexcept
        : ctorArgs(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ShaderDefineAxis{
    MStringView name;
    MVector<MStringView> values;


public:
    explicit ShaderDefineAxis(MetaArena& arena)noexcept
        : values(arena)
    {}
};

namespace ShaderCapabilityBit{
    inline constexpr u32 None                         = 0u;
    inline constexpr u32 SpvGroupNonUniform           = 1u << 0u;
    inline constexpr u32 SpvGroupNonUniformBallot     = 1u << 1u;
    inline constexpr u32 SpvGroupNonUniformArithmetic = 1u << 2u;
    inline constexpr u32 SpvGroupNonUniformVote       = 1u << 3u;
    inline constexpr u32 SpvGroupNonUniformShuffle    = 1u << 4u;
    inline constexpr u32 SpvRayQueryKHR               = 1u << 5u;
    inline constexpr u32 SpvInt64Atomics              = 1u << 6u;
    inline constexpr u32 SpvAtomicFloat32AddEXT       = 1u << 7u;
    inline constexpr u32 SpvAtomicFloat32MinMaxEXT    = 1u << 8u;
};

namespace KernelSemanticBit{
    inline constexpr u8 None             = 0u;
    inline constexpr u8 DispatchThreadId = 1u << 0u;
    inline constexpr u8 GroupThreadId    = 1u << 1u;
    inline constexpr u8 GroupId          = 1u << 2u;
    inline constexpr u8 GroupIndex       = 1u << 3u;
};

namespace NoexceptClauseKind{
    enum Enum : u8{
        NothrowDestructible = 0u,
        NothrowDefaultConstructible = 1u,
        ExprNoexcept = 2u,
    };
};

struct NoexceptLocalBinding{
    MStringView name;
    const TypeRef* type = nullptr;
    b8 isConst = false;
};

struct NoexceptSubexprBinding{
    const Expr* expr = nullptr;
    const TypeRef* type = nullptr;
    b8 preserveRefMode = false;
    b8 isMutableLvalue = false;
    b8 isConstRef = false;
};

struct NoexceptClause{
    NoexceptClauseKind::Enum kind = NoexceptClauseKind::NothrowDestructible;
    const TypeRef* targetType = nullptr;
    const Expr* expr = nullptr;
    const TypeRef* conversionTarget = nullptr;
    b8 staticCastBool = false;
    MVector<NoexceptLocalBinding> localBindings;
    MVector<NoexceptSubexprBinding> subexprBindings;


public:
    explicit NoexceptClause(MetaArena& arena)noexcept
        : localBindings(arena)
        , subexprBindings(arena)
    {}
};

struct MethodDecl{
    const ClassDecl* declaringClass = nullptr;
    AccessSpecifier::Enum access = AccessSpecifier::None;
    MStringView ownerClassName;
    MVector<MStringView> ownerTemplateParams;
    MVector<TemplateParamDecl> ownerTemplateParamDecls;
    MVector<TemplateParamDecl> templateParams;
    TypeRef* returnType = nullptr;
    MStringView name;
    MVector<ParamDecl> params;
    MVector<Stmt*> body;
    SourceSpan span;
    b8 hasBody = false;
    b8 isConst = false;
    b8 isOverride = false;
    b8 isConstructor = false;
    b8 isDestructor = false;
    b8 isOperator = false;
    b8 isInline = false;
    b8 isOutOfLine = false;
    b8 allowsCppUnwind = false;
    b8 declaredBodylessInImport = false;
    b8 forceNothrowContract = false;
    b8 isOpenVirtualContract = false;
    b8 hasSeparateForwardDecl = false;
    struct DeducedCppBaseInit{
        MStringView baseName;
        MVector<MStringView> argNames;
        b8 isNothrow = false;

        explicit DeducedCppBaseInit(MetaArena& arena)noexcept
            : argNames(arena)
        {}
    };
    MVector<DeducedCppBaseInit> deducedCppBaseInits;
    MVector<NoexceptClause> synthesizedNoexceptClauses;
    MVector<const ClassDecl*> noexceptClassDeps;
    MVector<const Stmt*> noexceptConstDeps;
    MVector<const MethodDecl*> noexceptFreeFnDeps;
    b8 isReflect = false;
    b8 usesScratchArena = false;
    b8 usesTaskScope = false;
    b8 injectsCallerArena = false;
    b8 returnsFromOwnerArena = false;
    b8 hasSynthesizedArenaParams = false;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    MStringView shaderStage;
    MStringView outputTopology;
    MStringView returnSemantic;
    MStringView shaderOptLevel;
    MStringView shaderCustomName;
    MVector<ShaderDefineAxis> shaderDefines;
    Array<MStringView, 3u> numThreads{};
    u32 deducedShaderCapabilityMask = ShaderCapabilityBit::None;
    u8 deducedKernelSemanticMask = KernelSemanticBit::None;
    usize minArgCount = 0u;
    b8 hasNumThreads = false;
    b8 hasShaderOpt = false;
    b8 isGpuKernel = false;
    b8 isMaterialLoader = false;
    b8 isSynthesizedGpuHelper = false;
    b8 isCapturedByGpuFor = false;
    u8 gpuKernelDim = 1u;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;
    b8 isCookDeferred = false;
    b8 isEarlyDepthStencil = false;
    b8 hasDefaultArgs = false;
    b8 isStatic = false;
    b8 returnsReference = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isCppExternMember = false;
    b8 isResolvedExtern = false;
    b8 isVariadic = false;
    b8 returnsBorrowedView = false;
    u32 byteViewArgMask = 0u;
    u32 platformLiteralArgMask = 0u;


public:
    explicit MethodDecl(MetaArena& arena)noexcept
        : ownerTemplateParams(arena)
        , ownerTemplateParamDecls(arena)
        , templateParams(arena)
        , params(arena)
        , body(arena)
        , deducedCppBaseInits(arena)
        , synthesizedNoexceptClauses(arena)
        , noexceptClassDeps(arena)
        , noexceptConstDeps(arena)
        , noexceptFreeFnDeps(arena)
        , shaderDefines(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName, isCppExternMember);
    }

    [[nodiscard]] constexpr b8 acceptsArgCount(const usize count)const noexcept{
        if(isVariadic)
            return count >= minArgCount;
        return params.size() == count || (hasDefaultArgs && count >= minArgCount && count <= params.size());
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct InterfaceDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    MVector<TypeRef*> baseInterfaces;
    MVector<MethodDecl*> methods;
    MStringView assetTypeName;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;


public:
    explicit InterfaceDecl(MetaArena& arena)noexcept
        : templateParams(arena)
        , baseInterfaces(arena)
        , methods(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassDecl{
    MStringView name;
    MVector<TemplateParamDecl> templateParams;
    MVector<TypeRef*> implementedInterfaces;
    MVector<MStringView> friendClasses;
    MVector<FieldDecl*> fields;
    MVector<FieldDecl*> orderedFields;
    MVector<MethodDecl*> methods;
    MStringView assetTypeName;
    MStringView systemTypeName;
    MStringView subsystemTypeName;
    MStringView componentTypeName;
    SourceSpan span;
    usize totalSize = 1u;
    usize totalAlign = 1u;
    usize recordAlignment = 0u;
    const ClassDecl* concreteBase = nullptr;
    b8 isExtensible = false;
    b8 isSerialize = false;
    b8 isReflect = false;
    b8 isArenaOwner = false;
    b8 needsClassArena = false;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    MStringView shaderOptLevel;
    MStringView shaderCustomName;
    MVector<ShaderDefineAxis> shaderDefines;
    b8 hasShaderOpt = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 isAbstract = false;
    b8 isCopyConstructible = true;
    b8 isMoveConstructible = true;
    b8 isCopyAssignable = true;
    b8 isMoveAssignable = true;
    b8 hasExplicitDestructor = false;
    b8 hasExplicitLayout = false;
    u8 arenaCtorMode = ArenaCtorMode::Default;
    b8 isSelfDefaulted = false;
    b8 isNothrowDefaultConstructible = false;
    b8 isSmallValue = false;
    b8 isBorrowView = false;
    b8 isBinarySerializable = false;
    b8 emitsBraceFieldInit = false;
    b8 isEqualitySwitch = false;
    b8 isNonThreadSafeContainer = false;
    b8 isPolymorphicBase = false;
    b8 isEmptyBase = false;
    b8 isGpuPipeline = false;
    b8 isMaterialConstant = false;
    b8 isMaterialMutable = false;
    b8 isMaterialInterface = false;
    b8 isMaterialContext = false;
    b8 isMaterialInstance = false;
    b8 isGpuStageIo = false;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;
    b8 isCookDeferred = false;
    struct ExternBaseCtorParam{
        MStringView canonicalType;
        b8 isConst = false;
        b8 isReference = false;
    };
    struct ExternBaseCtorInfo{
        u32 minArgs = 0u;
        b8 isNothrow = false;
        MVector<ExternBaseCtorParam> params;

        explicit ExternBaseCtorInfo(MetaArena& arena)noexcept
            : params(arena)
        {}
    };
    MVector<ExternBaseCtorInfo> externBaseConstructors;
    MVector<ExternBaseCtorParam> externImplicitConversions;


public:
    explicit ClassDecl(MetaArena& arena)noexcept
        : templateParams(arena)
        , implementedInterfaces(arena)
        , friendClasses(arena)
        , fields(arena)
        , orderedFields(arena)
        , methods(arena)
        , shaderDefines(arena)
        , externBaseConstructors(arena)
        , externImplicitConversions(arena)
    {}

    [[nodiscard]] constexpr b8 usesStaticClassArena()const noexcept{
        return isArenaOwner
            && assetTypeName.empty()
            && systemTypeName.empty()
            && subsystemTypeName.empty();
    }

    [[nodiscard]] constexpr b8 canBorrowMotherArena()const noexcept{
        return !isSerialize && !usesStaticClassArena() && subsystemTypeName.empty();
    }

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return IsDeclCppExtern(isExtern, isSlangExtern, requiredHeader, cppExportName);
    }

    [[nodiscard]] constexpr b8 usesArenaCtor()const noexcept{
        return (isArenaOwner && arenaCtorMode != ArenaCtorMode::Omit) || arenaCtorMode == ArenaCtorMode::First;
    }

    [[nodiscard]] constexpr b8 isMaterialBlock()const noexcept{
        return isMaterialConstant || isMaterialMutable;
    }

    [[nodiscard]] constexpr b8 isMaterialStruct()const noexcept{
        return isMaterialConstant || isMaterialMutable || isMaterialInterface;
    }
};

[[nodiscard]] constexpr const TemplateParamDecl* FindEnclosingTemplateParam(const ClassDecl* const ownerClass, const MethodDecl* const method, const MStringView name, const b8 wantConstValue)noexcept{
    if(method){
        if(const TemplateParamDecl* tp = FindTemplateParamByName(Span<const TemplateParamDecl>(method->templateParams.data(), method->templateParams.size()), name)){
            if((tp->constValueType != nullptr) == wantConstValue)
                return tp;
        }
    }
    if(ownerClass){
        if(const TemplateParamDecl* tp = FindTemplateParamByName(Span<const TemplateParamDecl>(ownerClass->templateParams.data(), ownerClass->templateParams.size()), name)){
            if((tp->constValueType != nullptr) == wantConstValue)
                return tp;
        }
    }
    return nullptr;
}

[[nodiscard]] constexpr b8 ShouldEmitCallableInHeader(const ClassDecl* const ownerClass, const MethodDecl& callable)noexcept{
    return callable.hasBody
        && ((ownerClass && !ownerClass->templateParams.empty())
            || !callable.templateParams.empty()
            || callable.isInline
            || callable.hasSynthesizedArenaParams);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassTemplateInstantiation{
    const ClassDecl* templateDecl = nullptr;
    MVector<TypeArg> templateArgs;
    MVector<FieldDecl*> orderedFields;
    usize totalSize = 1u;
    usize totalAlign = 1u;
    b8 needsClassArena = false;
    b8 isImported = false;


public:
    explicit ClassTemplateInstantiation(MetaArena& arena)noexcept
        : templateArgs(arena)
        , orderedFields(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ImportedCppHeader{
    MStringView headerPath;
    SourceSpan span;
    b8 isSystemHeader = true;
};

struct ImportedSlangHeader{
    MStringView headerPath;
    SourceSpan span;
    b8 isSystemHeader = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AssetRegistration{
    MStringView className;
    TypeRef* registrar;
    SourceSpan span;
};

struct RegistrationBinding{
    MStringView name;
    MStringView cppName;
    MStringView header;
    usize parameterCount = 0u;
};

struct RegistrationCall{
    MStringView cppName;
    MVector<MStringView> arguments;
};

struct StaticAssertion{
    Expr* condition;
    Expr* message;
};

struct ShaderGlobalDecl{
    ShaderGlobalKind::Enum kind = ShaderGlobalKind::GroupShared;
    TypeRef* type = nullptr;
    MStringView name;
    MStringView bindingText;
    MStringView setText;
    SourceSpan span;
    MStringView cppNamespace;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    b8 isImported = false;
    b8 isGloballyCoherent = false;
    b8 isGpuReachable = false;


public:
    explicit ShaderGlobalDecl(MetaArena&)noexcept{}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


enum class CookTimeDeferMode : u8{
    None = 0u,
    GpuEntrypointsOnly = 1u,
    StandaloneShaderAll = 2u,
};

struct TranslationUnit{
    struct ResolvedAdhdInclude{
        MString resolvedKey;
        MString canonicalPath;
    };

    AstNodePool astNodePool;
    MStringView shaderVirtualFilePath;
    MStringView sourceVirtualFilePath;
    MStringView namespaceWrapper;
    MStringView cppNamespace;
    MVector<MString> sourceFiles;
    MVector<StaticAssertion> staticAssertions;
    MVector<AssetRegistration> assetRegistrations;
    MVector<RegistrationBinding> registrationBindings;
    MVector<RegistrationCall> registrationCalls;
    MVector<MStringView> registrationHeaders;
    MVector<MStringView> requiredGlobalHeaders;
    MVector<MString> includedAdhdFiles;
    MVector<MString> includedAdhdResolvedKeys;
    MVector<ResolvedAdhdInclude> resolvedAdhdIncludes;
    MVector<MString> cppIncludedAdhdFiles;
    MVector<MString> resolvedIncludedFiles;
    MVector<MString> skippedGeneratedIncludeFiles;
    MVector<Stmt*> globalConstants;
    MVector<TypeAliasDecl*> typeAliases;
    MVector<EnumDecl*> enums;
    MVector<InterfaceDecl*> interfaces;
    MVector<ClassDecl*> classes;
    MVector<ClassTemplateInstantiation*> templateInstantiations;
    MVector<MethodDecl*> freeFunctions;
    MVector<MethodDecl*> outOfLineMethods;
    MVector<ShaderGlobalDecl*> shaderGlobals;
    MVector<ImportedCppHeader> importedCppHeaders;
    MVector<ImportedSlangHeader> importedSlangHeaders;
    b8 hasGpuCode = false;
    b8 skippedGeneratedInclude = false;
    b8 mainFileSkippedGeneratedInclude = false;
    CookTimeDeferMode cookTimeDeferMode = CookTimeDeferMode::None;


public:
    explicit TranslationUnit(MetaArena& arena)noexcept
        : astNodePool(arena)
        , sourceFiles(arena)
        , staticAssertions(arena)
        , assetRegistrations(arena)
        , registrationBindings(arena)
        , registrationCalls(arena)
        , registrationHeaders(arena)
        , requiredGlobalHeaders(arena)
        , includedAdhdFiles(arena)
        , includedAdhdResolvedKeys(arena)
        , resolvedAdhdIncludes(arena)
        , cppIncludedAdhdFiles(arena)
        , resolvedIncludedFiles(arena)
        , skippedGeneratedIncludeFiles(arena)
        , globalConstants(arena)
        , typeAliases(arena)
        , enums(arena)
        , interfaces(arena)
        , classes(arena)
        , templateInstantiations(arena)
        , freeFunctions(arena)
        , outOfLineMethods(arena)
        , shaderGlobals(arena)
        , importedCppHeaders(arena)
        , importedSlangHeaders(arena)
    {}

    [[nodiscard]] AStringView sourceFileForIndex(const u32 fileIndex)const noexcept{
        if(fileIndex < sourceFiles.size() && !sourceFiles[fileIndex].empty())
            return AStringView(sourceFiles[fileIndex].data(), sourceFiles[fileIndex].size());
        if(!sourceVirtualFilePath.empty())
            return sourceVirtualFilePath;
        return shaderVirtualFilePath;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

