// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_common.h"

#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ExternAttributeKind{
    enum Enum : u8{
        None = 0u,
        CppName,
        CppHeader,
        SlangName,
        SlangHeader,
    };
};


struct ProhibitedKeywordEntry{
    MStringView keyword;
    MStringView errorMessage;
};

struct ExternAttributeInfo{
    ExternAttributeKind::Enum kind;
    MStringView attrName;
    MStringView duplicateErrorMessage;
    MStringView argErrorMessage;
};

struct AccessSpecifierInfo{
    MStringView adhdKeyword;
    AccessSpecifier::Enum access;
    MStringView cppLabelPrefix;
    b8 maybeUnusedOnField;
};

struct ParamPassingModeInfo{
    MStringView adhdKeyword;
    ParamPassingMode::Enum mode;
};

namespace MethodQualifierKind{
    enum Enum : u8{
        Const = 0u,
        Override,
    };
};

struct MethodQualifierInfo{
    MethodQualifierKind::Enum kind;
    MStringView keyword;
    MStringView duplicateErrorMessage;
};

struct NestedTypeKeywordInfo{
    MStringView keyword;
    b8 isClassNestedKeyword;
};

struct ProhibitedMemberKeywordInfo{
    MStringView keyword;
    MStringView classErrorMessage;
    MStringView interfaceErrorMessage;
};

struct ParallelCoreInfo{
    MStringView adhdName;
    ParallelCoreKind::Enum core;
    MStringView cppCostEnum;
    MStringView cppTargetEnum;
};

struct ParallelPriorityInfo{
    MStringView adhdName;
    ParallelPriorityKind::Enum priority;
    MStringView cppPriorityEnum;
};

struct DiagnosticKindInfo{
    MStringView adhdKeyword;
    DiagnosticKind::Enum kind;
    MStringView defaultMacroPrefix;
    MStringView essentialMacroPrefix;
    MStringView defaultMsgMacroPrefix;
    MStringView essentialMsgMacroPrefix;
};

struct BoolLiteralInfo{
    MStringView adhdKeyword;
    i64 intValue;
};

struct EnumDeclKeywordInfo{
    MStringView adhdKeyword;
    b8 isFlag;
};

struct EnumSentryInfo{
    MStringView sentryName;
    b8 isReflected;
    MStringView enumErrorMessage;
    MStringView flagErrorMessage;
};

struct ProhibitedCallableAttributeInfo{
    MStringView attrName;
    MStringView errorMessage;
};


class KeywordSemantics final{
public:
    inline static constexpr MStringView s_OwnerResult = "owner_result";
    inline static constexpr MStringView s_RecordAlign = "align";
    inline static constexpr MStringView s_Friend = "friend";
    inline static constexpr MStringView s_ForwardParam = "forward";
    inline static constexpr MStringView s_CopyParam = "copy";
    inline static constexpr MStringView s_Borrow = "borrow";
    inline static constexpr MStringView s_Shader = "shader";
    inline static constexpr MStringView s_ShaderOpt = "shader_opt";
    inline static constexpr MStringView s_ShaderDefine = "shader_define";
    inline static constexpr MStringView s_ShaderName = "shader_name";
    inline static constexpr MStringView s_NumThreads = "numthreads";
    inline static constexpr MStringView s_WaveSize = "wavesize";
    inline static constexpr MStringView s_OutputTopology = "outputtopology";
    inline static constexpr MStringView s_Partitioning = "partitioning";
    inline static constexpr MStringView s_OutputControlPoints = "outputcontrolpoints";
    inline static constexpr MStringView s_PatchConstantFunc = "patchconstantfunc";
    inline static constexpr MStringView s_MaxTessFactor = "maxtessfactor";
    inline static constexpr MStringView s_MaxVertexCount = "maxvertexcount";
    inline static constexpr MStringView s_Instance = "instance";
    inline static constexpr MStringView s_EarlyDepthStencil = "earlydepthstencil";
    inline static constexpr MStringView s_ReturnSemantic = "return_semantic";
    inline static constexpr MStringView s_Semantic = "semantic";
    inline static constexpr MStringView s_VkLocation = "vk_location";
    inline static constexpr MStringView s_VkConstantId = "vk_constant_id";
    inline static constexpr MStringView s_SpecConst = "spec_const";
    inline static constexpr MStringView s_GroupShared = "groupshared";
    inline static constexpr MStringView s_VkBinding = "vk_binding";
    inline static constexpr MStringView s_PushConstant = "push_constant";
    inline static constexpr MStringView s_Unroll = "unroll";
    inline static constexpr MStringView s_ForceUnroll = "force_unroll";
    inline static constexpr MStringView s_Loop = "loop";
    inline static constexpr MStringView s_Branch = "branch";
    inline static constexpr MStringView s_Flatten = "flatten";
    inline static constexpr MStringView s_GloballyCoherent = "globallycoherent";
    inline static constexpr MStringView s_RowMajor = "row_major";
    inline static constexpr MStringView s_NoInterpolation = "nointerpolation";
    inline static constexpr MStringView s_NoPerspective = "noperspective";
    inline static constexpr MStringView s_Centroid = "centroid";
    inline static constexpr MStringView s_Sample = "sample";
    inline static constexpr MStringView s_PerPrimitive = "perprimitive";
    inline static constexpr MStringView s_GpuKernel = "gpu_kernel";
    inline static constexpr MStringView s_CpuThreshold = "cpu_threshold";
    inline static constexpr MStringView s_NoParamSpill = "no_param_spill";
    inline static constexpr MStringView s_RetiredNoParamSpillError = "'[no_param_spill]' is retired; push-constant vs. spill-buffer lowering is decided automatically by the adhd compiler";
    inline static constexpr MStringView s_GpuPipeline = "gpu_pipeline";
    inline static constexpr MStringView s_GpuInstantiate = "gpu_instantiate";
    inline static constexpr MStringView s_GpuFor = "gpu_for";
    inline static constexpr MStringView s_Topology = "topology";
    inline static constexpr MStringView s_Raster = "raster";
    inline static constexpr MStringView s_DepthStencil = "depth_stencil";
    inline static constexpr MStringView s_Blend = "blend";
    inline static constexpr MStringView s_RtFormats = "rt_formats";
    inline static constexpr MStringView s_DepthFormat = "depth_format";
    inline static constexpr MStringView s_SampleCount = "sample_count";
    inline static constexpr MStringView s_VertexFormat = "vertex_format";
    inline static constexpr MStringView s_VertexStream = "vertex_stream";
    inline static constexpr MStringView s_VertexInstanced = "vertex_instanced";
    inline static constexpr MStringView s_RayTracing = "ray_tracing";
    inline static constexpr MStringView s_RayHitGroup = "ray_hit_group";
    inline static constexpr MStringView s_RayStage = "ray_stage";
    inline static constexpr MStringView s_ShaderRecord = "shader_record";
    inline static constexpr MStringView s_UseStage = "use_stage";
    inline static constexpr MStringView s_MaterialConstant = "material_constant";
    inline static constexpr MStringView s_MaterialMutable = "material_mutable";
    inline static constexpr MStringView s_MaterialInterface = "material_interface";
    inline static constexpr MStringView s_MaterialContext = "material_context";
    inline static constexpr MStringView s_MaterialInstance = "material_instance";
    inline static constexpr MStringView s_MaterialLoader = "material_loader";

    inline static constexpr MStringView s_Class = "class";
    inline static constexpr MStringView s_Interface = "interface";
    inline static constexpr MStringView s_Type = "type";
    inline static constexpr MStringView s_Extern = "extern";
    inline static constexpr MStringView s_NamespaceWrapper = "namespace_wrapper";
    inline static constexpr MStringView s_StaticAssert = "static_assert";
    inline static constexpr MStringView s_Const = "const";
    inline static constexpr MStringView s_RetiredIn = "in";
    inline static constexpr MStringView s_RetiredInError = "'in' is retired in adhd; use 'const' instead";
    inline static constexpr MStringView s_Static = "static";
    inline static constexpr MStringView s_Operator = "operator";
    inline static constexpr MStringView s_Auto = "auto";
    inline static constexpr MStringView s_This = "this";
    inline static constexpr MStringView s_Lambda = "lambda";
    inline static constexpr MStringView s_Parallel = "parallel";
    inline static constexpr MStringView s_Else = "else";
    inline static constexpr MStringView s_Case = "case";
    inline static constexpr MStringView s_Default = "default";
    inline static constexpr MStringView s_While = "while";
    inline static constexpr MStringView s_Wait = "wait";

    inline static constexpr MStringView s_Using = "using";
    inline static constexpr MStringView s_RegisterAsset = "register_asset";
    inline static constexpr MStringView s_Registration = "registration";
    inline static constexpr MStringView s_Attribute = "attribute";

    inline static constexpr MStringView s_ExternAttrCppName = "cpp_name";
    inline static constexpr MStringView s_ExternAttrCppHeader = "cpp_header";
    inline static constexpr MStringView s_ExternAttrSlangName = "slang_name";
    inline static constexpr MStringView s_ExternAttrSlangHeader = "slang_header";
    inline static constexpr MStringView s_CpuTaskSchedulerType = "CpuTaskScheduler";
    inline static constexpr MStringView s_CpuTaskScopeType = "CpuTaskScope";
    inline static constexpr MStringView s_CpuTaskSchedulerCppName = "::NWB::Core::CpuTaskScheduler";
    inline static constexpr MStringView s_CpuTaskScopeCppName = "::NWB::Core::CpuTaskScope";
    inline static constexpr MStringView s_ParallelEachMethod = "parallelEach";
    inline static constexpr MStringView s_ProhibitedManualCpuTaskCallError = "manual CPU task scheduling calls ('submit*'/'parallelFor*'/'parallelRange') on 'CpuTaskScheduler'/'CpuTaskScope' are prohibited in adhd; use 'parallel', 'parallel_for', and 'wait' syntax instead";
    inline static constexpr MStringView s_ProhibitedParallelEachCallError = "manual 'parallelEach' task scheduling call is prohibited in adhd; use 'parallel_for' with 'eachRange' instead";


private:
    inline static constexpr Array<ProhibitedKeywordEntry, 20> s_ProhibitedTypeKeywords = {{
        { .keyword = s_RetiredIn,       .errorMessage = s_RetiredInError },
        { .keyword = "bool",            .errorMessage = "'bool' is prohibited in adhd; use 'b8'" },
        { .keyword = "int",             .errorMessage = "'int' is prohibited in adhd; use 'i32'" },
        { .keyword = "float",           .errorMessage = "'float' is prohibited in adhd; use 'f32'" },
        { .keyword = "double",          .errorMessage = "'double' is prohibited in adhd; use 'f64'" },
        { .keyword = "char",            .errorMessage = "'char' is prohibited in adhd; use 'u8' or 'i8'" },
        { .keyword = "short",           .errorMessage = "'short' is prohibited in adhd; use 'i16'" },
        { .keyword = "long",            .errorMessage = "'long' is prohibited in adhd; use 'i64'" },
        { .keyword = "unsigned",        .errorMessage = "'unsigned' is prohibited in adhd; use 'u32' or 'u64'" },
        { .keyword = "signed",          .errorMessage = "'signed' is prohibited in adhd; use 'i32' or 'i64'" },
        { .keyword = "NotNull",         .errorMessage = "'NotNull' is prohibited in adhd; use 'const T' or 'mut T'" },
        { .keyword = "ArenaBase",       .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "AssetArena",      .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "CookArena",       .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "GlobalArena",     .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "GraphicsArena",   .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "MetaArena",       .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "PersistentArena", .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "ScratchArena",    .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
        { .keyword = "TelemetryArena",  .errorMessage = "explicit '*Arena' types are prohibited in adhd; arenas are managed automatically by the adhd compiler" },
    }};

    inline static constexpr Array<ProhibitedKeywordEntry, 9> s_ProhibitedExprKeywords = {{
        { .keyword = "null",             .errorMessage = "'null' and 'nullptr' are prohibited in adhd; use Optional<T>" },
        { .keyword = "nullptr",          .errorMessage = "'null' and 'nullptr' are prohibited in adhd; use Optional<T>" },
        { .keyword = "new",              .errorMessage = "'new' and 'delete' are prohibited in adhd; use arena-backed containers" },
        { .keyword = "delete",           .errorMessage = "'new' and 'delete' are prohibited in adhd; use arena-backed containers" },
        { .keyword = "Move",             .errorMessage = "'Move' is prohibited in adhd; parameters borrow with 'const'/'mut' and last-use moves are automatic" },
        { .keyword = "dynamic_cast",     .errorMessage = "C++ cast keywords are prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'" },
        { .keyword = "static_cast",      .errorMessage = "C++ cast keywords are prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'" },
        { .keyword = "reinterpret_cast", .errorMessage = "C++ cast keywords are prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'" },
        { .keyword = "const_cast",       .errorMessage = "C++ cast keywords are prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'" },
    }};

    inline static constexpr Array<ProhibitedKeywordEntry, 7> s_ProhibitedStmtKeywords = {{
        { .keyword = s_RetiredIn, .errorMessage = s_RetiredInError },
        { .keyword = "try",       .errorMessage = "C++ exceptions ('try'/'catch'/'throw') are prohibited in adhd; use Optional<T> or Expected<T, E>" },
        { .keyword = "catch",     .errorMessage = "C++ exceptions ('try'/'catch'/'throw') are prohibited in adhd; use Optional<T> or Expected<T, E>" },
        { .keyword = "throw",     .errorMessage = "C++ exceptions ('try'/'catch'/'throw') are prohibited in adhd; use Optional<T> or Expected<T, E>" },
        { .keyword = "goto",      .errorMessage = "'goto' is prohibited in adhd" },
        { .keyword = "static",    .errorMessage = "'static' variables are prohibited in adhd" },
        { .keyword = "native",    .errorMessage = "'native' blocks are prohibited in adhd; bind C++ headers via typed 'extern' declarations and separate '.h'/'.cpp' files" },
    }};

    inline static constexpr Array<ProhibitedKeywordEntry, 9> s_ProhibitedTopLevelKeywords = {{
        { .keyword = s_RetiredIn,  .errorMessage = s_RetiredInError },
        { .keyword = "namespace",  .errorMessage = "explicit 'namespace' declarations are prohibited in adhd; namespaces are derived from file paths" },
        { .keyword = "struct",     .errorMessage = "'struct' is prohibited in adhd; use 'class' (or '[serialize] class' for 1-byte packed binary layout)" },
        { .keyword = "union",      .errorMessage = "'union' is prohibited in adhd" },
        { .keyword = "static",     .errorMessage = "'static' is prohibited in adhd" },
        { .keyword = "template",   .errorMessage = "C++ 'template' keyword is prohibited in adhd; write '<T>' directly on declarations" },
        { .keyword = "inline",     .errorMessage = "'inline' is prohibited in adhd; inlining is decided automatically by the adhd compiler" },
        { .keyword = "noinline",   .errorMessage = "'noinline' is prohibited in adhd; inlining is decided automatically by the adhd compiler" },
        { .keyword = "native",     .errorMessage = "'native' blocks are prohibited in adhd; bind C++ headers via typed 'extern' declarations and separate '.h'/'.cpp' files" },
    }};

    inline static constexpr Array<ProhibitedKeywordEntry, 3> s_ProhibitedTemplateParamKeywords = {{
        { .keyword = s_RetiredIn, .errorMessage = s_RetiredInError },
        { .keyword = "typename",  .errorMessage = "do not write 'typename' or 'class' inside '<...>' template parameters in adhd" },
        { .keyword = "class",     .errorMessage = "do not write 'typename' or 'class' inside '<...>' template parameters in adhd" },
    }};

    inline static constexpr Array<ProhibitedKeywordEntry, 1> s_ProhibitedPostfixKeywords = {{
        { .keyword = "as", .errorMessage = "Rust-style 'as' cast is prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'" },
    }};

    inline static constexpr Array<ExternAttributeInfo, 4> s_ExternAttributes = {{
        { .kind = ExternAttributeKind::CppName,     .attrName = "cpp_name",     .duplicateErrorMessage = "duplicate '[cpp_name]' attribute",     .argErrorMessage = "'[cpp_name(\"...\")]' requires a single non-empty string literal argument" },
        { .kind = ExternAttributeKind::CppHeader,   .attrName = "cpp_header",   .duplicateErrorMessage = "duplicate '[cpp_header]' attribute",   .argErrorMessage = "'[cpp_header(\"...\")]' requires a single non-empty string literal argument" },
        { .kind = ExternAttributeKind::SlangName,   .attrName = "slang_name",   .duplicateErrorMessage = "duplicate '[slang_name]' attribute",   .argErrorMessage = "'[slang_name(\"...\")]' requires a single non-empty string literal argument" },
        { .kind = ExternAttributeKind::SlangHeader, .attrName = "slang_header", .duplicateErrorMessage = "duplicate '[slang_header]' attribute", .argErrorMessage = "'[slang_header(\"...\")]' requires a single non-empty string literal argument" },
    }};

    inline static constexpr Array<AccessSpecifierInfo, 3> s_AccessSpecifiers = {{
        { .adhdKeyword = "public",    .access = AccessSpecifier::Public,    .cppLabelPrefix = "public:\r\n    ",    .maybeUnusedOnField = false },
        { .adhdKeyword = "private",   .access = AccessSpecifier::Private,   .cppLabelPrefix = "private:\r\n    ",   .maybeUnusedOnField = true  },
        { .adhdKeyword = "protected", .access = AccessSpecifier::Protected, .cppLabelPrefix = "protected:\r\n    ", .maybeUnusedOnField = false },
    }};

    inline static constexpr Array<ParamPassingModeInfo, 3> s_ParamPassingModes = {{
        { .adhdKeyword = "const", .mode = ParamPassingMode::Const },
        { .adhdKeyword = "mut",   .mode = ParamPassingMode::Mut   },
        { .adhdKeyword = "out",   .mode = ParamPassingMode::Out   },
    }};

    inline static constexpr Array<MethodQualifierInfo, 2> s_MethodQualifiers = {{
        { .kind = MethodQualifierKind::Const,    .keyword = "const",    .duplicateErrorMessage = "duplicate 'const' qualifier on method"    },
        { .kind = MethodQualifierKind::Override, .keyword = "override", .duplicateErrorMessage = "duplicate 'override' qualifier on method" },
    }};

    inline static constexpr Array<NestedTypeKeywordInfo, 8> s_NestedTypeKeywords = {{
        { .keyword = "class",     .isClassNestedKeyword = true  },
        { .keyword = "struct",    .isClassNestedKeyword = true  },
        { .keyword = "interface", .isClassNestedKeyword = true  },
        { .keyword = "enum",      .isClassNestedKeyword = true  },
        { .keyword = "flag",      .isClassNestedKeyword = true  },
        { .keyword = "union",     .isClassNestedKeyword = true  },
        { .keyword = "type",      .isClassNestedKeyword = true  },
        { .keyword = "namespace", .isClassNestedKeyword = false },
    }};

    inline static constexpr Array<ProhibitedMemberKeywordInfo, 4> s_ProhibitedMemberKeywords = {{
        { .keyword = "static",   .classErrorMessage = "'static' members are prohibited in adhd",                                                                     .interfaceErrorMessage = "'static' methods and members are prohibited inside 'interface' in adhd" },
        { .keyword = "virtual",  .classErrorMessage = "'virtual' is prohibited in adhd; declare contracts in an 'interface' and mark implementations with 'override'", .interfaceErrorMessage = "'virtual' keyword is prohibited in adhd; interface methods are implicitly abstract contracts" },
        { .keyword = "inline",   .classErrorMessage = "'inline' and 'noinline' are prohibited in adhd; inlining is decided automatically by the adhd compiler",      .interfaceErrorMessage = "'inline' and 'noinline' are prohibited in adhd; inlining is decided automatically by the adhd compiler" },
        { .keyword = "noinline", .classErrorMessage = "'inline' and 'noinline' are prohibited in adhd; inlining is decided automatically by the adhd compiler",      .interfaceErrorMessage = "'inline' and 'noinline' are prohibited in adhd; inlining is decided automatically by the adhd compiler" },
    }};

    inline static constexpr Array<ParallelCoreInfo, 4> s_ParallelCores = {{
        { .adhdName = "Any",        .core = ParallelCoreKind::Any,        .cppCostEnum = "Any",   .cppTargetEnum = "Worker"     },
        { .adhdName = "Heavy",      .core = ParallelCoreKind::Heavy,      .cppCostEnum = "Heavy", .cppTargetEnum = "Worker"     },
        { .adhdName = "Light",      .core = ParallelCoreKind::Light,      .cppCostEnum = "Light", .cppTargetEnum = "Worker"     },
        { .adhdName = "MainThread", .core = ParallelCoreKind::MainThread, .cppCostEnum = "Any",   .cppTargetEnum = "MainThread" },
    }};

    inline static constexpr Array<ParallelPriorityInfo, 3> s_ParallelPriorities = {{
        { .adhdName = "Normal",     .priority = ParallelPriorityKind::Normal,     .cppPriorityEnum = "Normal"     },
        { .adhdName = "Critical",   .priority = ParallelPriorityKind::Critical,   .cppPriorityEnum = "Critical"   },
        { .adhdName = "Background", .priority = ParallelPriorityKind::Background, .cppPriorityEnum = "Background" },
    }};

    inline static constexpr Array<DiagnosticKindInfo, 4> s_DiagnosticKinds = {{
        { .adhdKeyword = "assert",  .kind = DiagnosticKind::Assert,  .defaultMacroPrefix = "FOUNDATION_ASSERT(",   .essentialMacroPrefix = "FOUNDATION_FATAL_ASSERT(",     .defaultMsgMacroPrefix = "FOUNDATION_ASSERT_MSG(", .essentialMsgMacroPrefix = "FOUNDATION_FATAL_ASSERT_MSG("  },
        { .adhdKeyword = "info",    .kind = DiagnosticKind::Info,    .defaultMacroPrefix = "NWB_LOGGER_INFO(",     .essentialMacroPrefix = "NWB_LOGGER_ESSENTIAL_INFO(",   .defaultMsgMacroPrefix = "NWB_LOGGER_INFO(",       .essentialMsgMacroPrefix = "NWB_LOGGER_ESSENTIAL_INFO("    },
        { .adhdKeyword = "warning", .kind = DiagnosticKind::Warning, .defaultMacroPrefix = "NWB_LOGGER_WARNING(",  .essentialMacroPrefix = "NWB_LOGGER_CRITICAL_WARNING(", .defaultMsgMacroPrefix = "NWB_LOGGER_WARNING(",    .essentialMsgMacroPrefix = "NWB_LOGGER_CRITICAL_WARNING("  },
        { .adhdKeyword = "error",   .kind = DiagnosticKind::Error,   .defaultMacroPrefix = "NWB_LOGGER_ERROR(",    .essentialMacroPrefix = "NWB_LOGGER_FATAL(",            .defaultMsgMacroPrefix = "NWB_LOGGER_ERROR(",      .essentialMsgMacroPrefix = "NWB_LOGGER_FATAL("             },
    }};

    inline static constexpr Array<BoolLiteralInfo, 2> s_BoolLiterals = {{
        { .adhdKeyword = "true",  .intValue = 1 },
        { .adhdKeyword = "false", .intValue = 0 },
    }};

    inline static constexpr Array<EnumDeclKeywordInfo, 2> s_EnumDeclKeywords = {{
        { .adhdKeyword = "enum", .isFlag = false },
        { .adhdKeyword = "flag", .isFlag = true  },
    }};

    inline static constexpr Array<EnumSentryInfo, 2> s_EnumSentries = {{
        { .sentryName = "kCount", .isReflected = false, .enumErrorMessage = "",                                                    .flagErrorMessage = "" },
        { .sentryName = "Count",  .isReflected = true,  .enumErrorMessage = "use 'kCount' instead of 'Count' for enum count sentries", .flagErrorMessage = "use 'kCount' instead of 'Count' for flag count sentries" },
    }};

    inline static constexpr Array<ProhibitedCallableAttributeInfo, 7> s_ProhibitedCallableAttributes = {{
        { .attrName = "inline",                     .errorMessage = "'inline' and 'noinline' attributes are prohibited in adhd; inlining is decided automatically by the adhd compiler" },
        { .attrName = "noinline",                   .errorMessage = "'inline' and 'noinline' attributes are prohibited in adhd; inlining is decided automatically by the adhd compiler" },
        { .attrName = "require",                    .errorMessage = "'require' attribute is prohibited in adhd; SPIR-V shader capabilities are decided automatically by the adhd compiler" },
        { .attrName = "shader_ray_query",           .errorMessage = "'shader_ray_query' attribute is prohibited in adhd; RayQuery capability is decided automatically by the adhd compiler" },
        { .attrName = "shader_mesh_compute_shadow", .errorMessage = "'shader_mesh_compute_shadow' attribute is prohibited in adhd; mesh compute shadow variants are decided automatically by the adhd compiler" },
        { .attrName = "domain",                     .errorMessage = "'[domain(...)]' attribute is prohibited in adhd; tessellation domain is decided automatically from 'SV_TessFactor' array size (2=isoline, 3=tri, 4=quad)" },
        { .attrName = s_NoParamSpill,               .errorMessage = s_RetiredNoParamSpillError },
    }};

    inline static constexpr Array<MStringView, 5> s_ProhibitedGeometryInputPrimitiveAttributes = {{
        "point",
        "line",
        "triangle",
        "lineadj",
        "triangleadj",
    }};

    inline static constexpr Array<MStringView, 2> s_UnresolvedArenaMembers = {{
        "arena",
        "scratchArena",
    }};

    inline static constexpr Array<MStringView, 8> s_ProhibitedManualCpuTaskMethods = {{
        "submit",
        "submitDetached",
        "submitChecked",
        "submitDetachedChecked",
        "submitRepeated",
        "parallelFor",
        "parallelForChecked",
        "parallelRange",
    }};

    inline static constexpr Array<MStringView, 8> s_UnresolvedArenaVars = {{
        "arena",
        "m_arena",
        "m_inputArena",
        "scratchArena",
        "m_scratchArena",
        "assetArena",
        "outputArena",
        "resultArena",
    }};


private:
    template<usize N>
    [[nodiscard]] static constexpr MStringView LookupProhibitedKeywordError(const Array<ProhibitedKeywordEntry, N>& table, const MStringView text)noexcept{
        for(const ProhibitedKeywordEntry& entry : table){
            if(text == entry.keyword)
                return entry.errorMessage;
        }
        return {};
    }


public:
    [[nodiscard]] static constexpr ExternAttributeKind::Enum TryParseExternAttribute(const MStringView text, MStringView* outDuplicateError = nullptr, MStringView* outArgError = nullptr)noexcept{
        for(const ExternAttributeInfo& entry : s_ExternAttributes){
            if(text == entry.attrName){
                if(outDuplicateError) *outDuplicateError = entry.duplicateErrorMessage;
                if(outArgError) *outArgError = entry.argErrorMessage;
                return entry.kind;
            }
        }
        return ExternAttributeKind::None;
    }

    [[nodiscard]] static constexpr b8 IsThisKeyword(const MStringView text)noexcept{
        return text == s_This;
    }

    [[nodiscard]] static constexpr b8 IsCpuTaskSchedulerOrScopeType(const MStringView adhdTypeName, const MStringView cppExportName = {})noexcept{
        return adhdTypeName == s_CpuTaskSchedulerType || adhdTypeName == s_CpuTaskScopeType || cppExportName == s_CpuTaskSchedulerCppName || cppExportName == s_CpuTaskScopeCppName;
    }

    [[nodiscard]] static constexpr b8 IsProhibitedManualCpuTaskMethod(const MStringView methodName)noexcept{
        for(const MStringView entry : s_ProhibitedManualCpuTaskMethods){
            if(methodName == entry)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsParallelWaitKeyword(const MStringView text)noexcept{
        return text == s_Wait;
    }

    [[nodiscard]] static constexpr const AccessSpecifierInfo* FindAccessSpecifierInfo(const AccessSpecifier::Enum access)noexcept{
        for(const AccessSpecifierInfo& entry : s_AccessSpecifiers){
            if(entry.access == access)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr AccessSpecifier::Enum ParseAccessSpecifierKeyword(const MStringView text)noexcept{
        for(const AccessSpecifierInfo& entry : s_AccessSpecifiers){
            if(text == entry.adhdKeyword)
                return entry.access;
        }
        return AccessSpecifier::None;
    }

    [[nodiscard]] static constexpr ParamPassingMode::Enum ParseParamPassingModeKeyword(const MStringView text)noexcept{
        for(const ParamPassingModeInfo& entry : s_ParamPassingModes){
            if(text == entry.adhdKeyword)
                return entry.mode;
        }
        return ParamPassingMode::None;
    }

    [[nodiscard]] static constexpr b8 IsMethodQualifierKeyword(const MStringView text)noexcept{
        for(const MethodQualifierInfo& entry : s_MethodQualifiers){
            if(text == entry.keyword)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr Span<const MethodQualifierInfo> MethodQualifiers()noexcept{
        return s_MethodQualifiers;
    }

    [[nodiscard]] static constexpr b8 IsNestedTypeKeyword(const MStringView text, const b8 classScopeOnly = false)noexcept{
        for(const NestedTypeKeywordInfo& entry : s_NestedTypeKeywords){
            if((!classScopeOnly || entry.isClassNestedKeyword) && text == entry.keyword)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedTypeKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedTypeKeywords, text);
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedExprKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedExprKeywords, text);
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedStmtKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedStmtKeywords, text);
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedTopLevelKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedTopLevelKeywords, text);
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedMemberKeywordError(const MStringView text, const b8 isInterface)noexcept{
        for(const ProhibitedMemberKeywordInfo& entry : s_ProhibitedMemberKeywords){
            if(text == entry.keyword)
                return isInterface ? entry.interfaceErrorMessage : entry.classErrorMessage;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedTemplateParamKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedTemplateParamKeywords, text);
    }

    [[nodiscard]] static constexpr const ParallelCoreInfo* FindParallelCoreInfo(const ParallelCoreKind::Enum core)noexcept{
        for(const ParallelCoreInfo& entry : s_ParallelCores){
            if(entry.core == core)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr const ParallelPriorityInfo* FindParallelPriorityInfo(const ParallelPriorityKind::Enum priority)noexcept{
        for(const ParallelPriorityInfo& entry : s_ParallelPriorities){
            if(entry.priority == priority)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr const DiagnosticKindInfo* FindDiagnosticKindInfo(const DiagnosticKind::Enum kind)noexcept{
        for(const DiagnosticKindInfo& entry : s_DiagnosticKinds){
            if(entry.kind == kind)
                return &entry;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedCallableAttributeError(const MStringView attrName)noexcept{
        for(const ProhibitedCallableAttributeInfo& entry : s_ProhibitedCallableAttributes){
            if(attrName == entry.attrName)
                return entry.errorMessage;
        }
        return {};
    }

    [[nodiscard]] static constexpr b8 IsProhibitedGeometryInputPrimitiveAttr(const MStringView attrName)noexcept{
        for(const MStringView entry : s_ProhibitedGeometryInputPrimitiveAttributes){
            if(attrName == entry)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 TryParseParallelCoreKind(const MStringView text, ParallelCoreKind::Enum& outCore)noexcept{
        for(const ParallelCoreInfo& entry : s_ParallelCores){
            if(text == entry.adhdName){
                outCore = entry.core;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 TryParseParallelPriorityKind(const MStringView text, ParallelPriorityKind::Enum& outPriority)noexcept{
        for(const ParallelPriorityInfo& entry : s_ParallelPriorities){
            if(text == entry.adhdName){
                outPriority = entry.priority;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 TryParseDiagnosticKind(const MStringView text, DiagnosticKind::Enum& outKind)noexcept{
        for(const DiagnosticKindInfo& entry : s_DiagnosticKinds){
            if(text == entry.adhdKeyword){
                outKind = entry.kind;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 TryParseBoolLiteral(const MStringView text, i64* outVal = nullptr)noexcept{
        for(const BoolLiteralInfo& entry : s_BoolLiterals){
            if(text == entry.adhdKeyword){
                if(outVal) *outVal = entry.intValue;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsBoolLiteralText(const MStringView text)noexcept{
        return TryParseBoolLiteral(text);
    }

    [[nodiscard]] static constexpr b8 TryParseEnumDeclKeyword(const MStringView text, b8* outIsFlag = nullptr)noexcept{
        for(const EnumDeclKeywordInfo& entry : s_EnumDeclKeywords){
            if(text == entry.adhdKeyword){
                if(outIsFlag) *outIsFlag = entry.isFlag;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr MStringView EnumDeclKeyword(const b8 isFlag)noexcept{
        for(const EnumDeclKeywordInfo& entry : s_EnumDeclKeywords){
            if(isFlag == entry.isFlag)
                return entry.adhdKeyword;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView ParamPassingModeKeyword(const ParamPassingMode::Enum mode)noexcept{
        for(const ParamPassingModeInfo& entry : s_ParamPassingModes){
            if(mode == entry.mode)
                return entry.adhdKeyword;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindProhibitedPostfixKeywordError(const MStringView text)noexcept{
        return LookupProhibitedKeywordError(s_ProhibitedPostfixKeywords, text);
    }

    [[nodiscard]] static constexpr b8 IsEnumSentryReflected(const MStringView text)noexcept{
        for(const EnumSentryInfo& entry : s_EnumSentries){
            if(!entry.isReflected && text == entry.sentryName)
                return false;
        }
        return true;
    }

    [[nodiscard]] static constexpr MStringView FindForbiddenEnumSentryError(const MStringView text, const b8 isFlag)noexcept{
        for(const EnumSentryInfo& entry : s_EnumSentries){
            if(text == entry.sentryName && !entry.enumErrorMessage.empty())
                return isFlag ? entry.flagErrorMessage : entry.enumErrorMessage;
        }
        return {};
    }

    [[nodiscard]] static constexpr b8 IsUnresolvedArenaMemberName(const MStringView text)noexcept{
        for(const MStringView entry : s_UnresolvedArenaMembers){
            if(text == entry)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsUnresolvedArenaVarName(const MStringView text)noexcept{
        for(const MStringView entry : s_UnresolvedArenaVars){
            if(text == entry)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 EqualsAsciiIgnoreCase(const MStringView a, const MStringView b)noexcept{
        return ::EqualsAsciiIgnoreCase(a, b);
    }

    [[nodiscard]] static constexpr b8 IsSystemValueSemantic(const MStringView semantic)noexcept{
        if(semantic.size() < 3u)
            return false;
        return (semantic[0] == 'S' || semantic[0] == 's') && (semantic[1] == 'V' || semantic[1] == 'v') && semantic[2] == '_';
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

