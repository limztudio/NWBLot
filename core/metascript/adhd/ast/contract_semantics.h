// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../global.h"

#include <global/array.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ClassRoleKind{
    enum Enum : u8{
        Asset,
        System,
        Component,
        Subsystem,
        Logic,
    };
};

namespace PreambleHeaderGroup{
    enum Enum : u8{
        NameLiteralOnly,
        ScalarLiteralOnly,
        GlobalBase,
        CoreBase,
        HeaderDiagnostic,
        HeaderTaskScope,
        SourceDefault,
    };
};

struct ClassRoleContractInfo{
    ClassRoleKind::Enum role;
    MStringView implicitInterfaceAdhdName;
    MStringView cppBaseTypeOrTemplate;
    MStringView defineMacroName;
    MStringView typeNameStaticMethod;
    MStringView typeNameStaticField;
    MStringView typeTextStaticField;
    MStringView requiredPreambleHeader;
};

struct AutoOverrideMethodInfo{
    ClassRoleKind::Enum role;
    MStringView methodName;
};

struct AssetCodecContractInfo{
    usize hookParamCount;
    MStringView defineCodecMacro;
    MStringView registrarCppType;
    MStringView factoryCppTemplate;
    MStringView assetNameSuffix;
    MStringView shortCodecSuffix;
    MStringView fullCodecSuffix;
    MStringView registrarHeader;
};

struct SubsystemContractInfo{
    MStringView assetArenaCppType;
    MStringView typedAssetBase;
    MStringView assetVectorTemplate;
    MStringView assetRefTemplate;
};

struct NamespacePreambleConfig{
    MStringView namespaceMatch;
    MStringView headerText;
    b8 isPrefixMatch = false;
};

struct SubsystemCodegenConfig{
    MStringView requiredPreambleHeader;
    MStringView familyType;
    MStringView descriptorType;
    MStringView loadFunction;
    MStringView validateFunction;

    [[nodiscard]] constexpr b8 valid()const noexcept{
        return !requiredPreambleHeader.empty() && !familyType.empty() && !descriptorType.empty() && !loadFunction.empty() && !validateFunction.empty();
    }
};

struct PreambleHeaderInfo{
    PreambleHeaderGroup::Enum group;
    MStringView headerText;
};


class ContractSemantics final{
public:
    inline static constexpr MStringView s_AdhdExtension = ".adhd";
    inline static constexpr MStringView s_GeneratedHeaderSuffix = ".adhd.h";
    inline static constexpr MStringView s_GeneratedSourceSuffix = ".adhd.cpp";
    inline static constexpr MStringView s_GeneratedSlangSuffix = ".adhd.slangi";
    inline static constexpr MStringView s_DefaultRootNamespace = "NWB";
    inline static constexpr MStringView s_EngineNamespaceHeader = "<engine_namespace.h>";
    inline static constexpr MStringView s_FallbackModuleStem = "module";
    inline static constexpr MStringView s_CppScopeSeparator = "::";
    inline static constexpr MStringView s_EnumInnerName = "Enum";
    inline static constexpr MStringView s_FlagInnerName = "Flag";
    inline static constexpr MStringView s_EnumScopeSuffix = "::Enum";
    inline static constexpr MStringView s_FlagScopeSuffix = "::Flag";
    inline static constexpr MStringView s_MaskScopeSuffix = "::Mask";
    inline static constexpr MStringView s_CppArenaTemplateScopeSep = "<::ArenaBase>::";
    inline static constexpr MStringView s_GlobalIncludePrefix = "<global/";
    inline static constexpr MStringView s_GlobalExternPreludePath = "core/metascript/adhd/export_global_prelude.adhd";
    inline static constexpr MStringView s_AssetRegistrationType = "TypedAssetRegistration";
    inline static constexpr MStringView s_FamilyCookRegistrationType = "FamilyCookRegistration";
    inline static constexpr MStringView s_NonStandaloneAssetRegistrationType = "NonStandaloneAssetRegistration";
    inline static constexpr MStringView s_CompositeRootRegistrationType = "CompositeRootRegistration";
    inline static constexpr MStringView s_CodecRegistrationType = "AssetCodecRegistration";
    inline static constexpr MStringView s_CoreExternPreludePath = "core/metascript/adhd/export_core_prelude.adhd";

    inline static constexpr Array<ClassRoleContractInfo, 5> s_ClassRoleContracts = {{
        {
            .role = ClassRoleKind::Asset,
            .implicitInterfaceAdhdName = "IAsset",
            .cppBaseTypeOrTemplate = "::NWB::Core::Assets::TypedAsset",
            .defineMacroName = "NWB_DEFINE_ASSET_TYPE",
            .typeNameStaticMethod = "AssetTypeName",
            .typeNameStaticField = "s_AssetTypeName",
            .typeTextStaticField = "s_AssetTypeText",
            .requiredPreambleHeader = "<core/assets/module.h>",
        },
        {
            .role = ClassRoleKind::System,
            .implicitInterfaceAdhdName = "ISystem",
            .cppBaseTypeOrTemplate = "::NWB::Core::ECS::ISystem",
            .defineMacroName = "NWB_DEFINE_SYSTEM_TYPE",
            .typeNameStaticMethod = "SystemTypeName",
            .typeNameStaticField = "s_SystemTypeName",
            .typeTextStaticField = "s_SystemTypeText",
            .requiredPreambleHeader = "<core/ecs/system.h>",
        },
        {
            .role = ClassRoleKind::Component,
            .implicitInterfaceAdhdName = "",
            .cppBaseTypeOrTemplate = "",
            .defineMacroName = "NWB_DEFINE_COMPONENT_TYPE",
            .typeNameStaticMethod = "ComponentTypeName",
            .typeNameStaticField = "s_ComponentTypeName",
            .typeTextStaticField = "s_ComponentTypeText",
            .requiredPreambleHeader = "<core/ecs/component.h>",
        },
        {
            .role = ClassRoleKind::Subsystem,
            .implicitInterfaceAdhdName = "ISubsystem",
            .cppBaseTypeOrTemplate = "::NWB::Core::Assets::TypedAsset",
            .defineMacroName = "NWB_DEFINE_ASSET_TYPE",
            .typeNameStaticMethod = "AssetTypeName",
            .typeNameStaticField = "s_AssetTypeName",
            .typeTextStaticField = "s_AssetTypeText",
            .requiredPreambleHeader = "",
        },
        {
            .role = ClassRoleKind::Logic,
            .implicitInterfaceAdhdName = "ILogic",
            .cppBaseTypeOrTemplate = "::NWB::Core::ECS::ILogic",
            .defineMacroName = "",
            .typeNameStaticMethod = "LogicScriptPath",
            .typeNameStaticField = "s_LogicScriptPath",
            .typeTextStaticField = "s_LogicScriptPathText",
            .requiredPreambleHeader = "<core/ecs/logic.h>",
        },
    }};

    inline static constexpr Array<AutoOverrideMethodInfo, 8> s_AutoOverrideMethods = {{
        { .role = ClassRoleKind::System, .methodName = "prepare" },
        { .role = ClassRoleKind::System, .methodName = "update" },
        { .role = ClassRoleKind::System, .methodName = "taskOptions" },
        { .role = ClassRoleKind::System, .methodName = "requiresExclusiveWorldAccess" },
        { .role = ClassRoleKind::Logic,  .methodName = "onStart" },
        { .role = ClassRoleKind::Logic,  .methodName = "onUpdate" },
        { .role = ClassRoleKind::Logic,  .methodName = "onFixedUpdate" },
        { .role = ClassRoleKind::Logic,  .methodName = "onDestroy" },
    }};

private:
    inline static constexpr Array<PreambleHeaderInfo, 20> s_PreambleHeaders = {{
        { .group = PreambleHeaderGroup::NameLiteralOnly,   .headerText = "<global/name.h>" },
        { .group = PreambleHeaderGroup::ScalarLiteralOnly, .headerText = "<global/type.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/global.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/atomic_identity.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/binary_big_endian.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/binary_little_endian.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/numeric_range.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/simdmath.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/inplace_function.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/not_null.h>" },
        { .group = PreambleHeaderGroup::GlobalBase,        .headerText = "<global/termination.h>" },
        { .group = PreambleHeaderGroup::HeaderDiagnostic,  .headerText = "<global/assert.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/alloc/global.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/alloc/general.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/alloc/scratch.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/alloc/adhd_arena.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/assets/ref.h>" },
        { .group = PreambleHeaderGroup::CoreBase,          .headerText = "<core/ecs/entity_id.h>" },
        { .group = PreambleHeaderGroup::HeaderDiagnostic,  .headerText = "<core/common/log.h>" },
        { .group = PreambleHeaderGroup::HeaderTaskScope,   .headerText = "<core/task/cpu/scheduler.h>" },
    }};


public:
    inline static constexpr AssetCodecContractInfo s_AssetCodec{
        .hookParamCount = 1u,
        .defineCodecMacro = "NWB_DEFINE_ASSET_CODEC",
        .registrarCppType = "::NWB::Core::Assets::AssetCodecAutoRegistrar",
        .factoryCppTemplate = "::NWB::Core::Assets::CreateAssetCodec",
        .assetNameSuffix = "Asset",
        .shortCodecSuffix = "Codec",
        .fullCodecSuffix = "AssetCodec",
        .registrarHeader = "<core/assets/auto_registration.h>",
    };
    inline static constexpr SubsystemContractInfo s_Subsystem{
        .assetArenaCppType = "::NWB::Core::Assets::AssetArena",
        .typedAssetBase = "::NWB::Core::Assets::TypedAsset",
        .assetVectorTemplate = "::NWB::Core::Assets::AssetVector",
        .assetRefTemplate = "::NWB::Core::Assets::AssetRef",
    };


public:
    [[nodiscard]] static constexpr MStringView EnumInnerName(const b8 isFlag)noexcept{
        return isFlag ? s_FlagInnerName : s_EnumInnerName;
    }

    [[nodiscard]] static constexpr b8 HasWrappedNwbEnumSuffix(const MStringView cppExportName)noexcept{
        return cppExportName.ends_with(s_EnumScopeSuffix) || cppExportName.ends_with(s_FlagScopeSuffix) || cppExportName.ends_with(s_MaskScopeSuffix);
    }

    [[nodiscard]] static constexpr MStringView StripWrappedNwbEnumSuffix(MStringView scopeName)noexcept{
        if(scopeName.size() > s_EnumScopeSuffix.size() && scopeName.ends_with(s_EnumScopeSuffix))
            scopeName.remove_suffix(s_EnumScopeSuffix.size());
        else if(scopeName.size() > s_FlagScopeSuffix.size() && scopeName.ends_with(s_FlagScopeSuffix))
            scopeName.remove_suffix(s_FlagScopeSuffix.size());
        else if(scopeName.size() > s_MaskScopeSuffix.size() && scopeName.ends_with(s_MaskScopeSuffix))
            scopeName.remove_suffix(s_MaskScopeSuffix.size());
        return scopeName;
    }

    [[nodiscard]] static constexpr MStringView ResolveAssetCodecSuffix(const MStringView className)noexcept{
        return className.ends_with(s_AssetCodec.assetNameSuffix) ? s_AssetCodec.shortCodecSuffix : s_AssetCodec.fullCodecSuffix;
    }

    [[nodiscard]] static constexpr const ClassRoleContractInfo* FindClassRoleContract(const ClassRoleKind::Enum role)noexcept{
        for(const ClassRoleContractInfo& info : s_ClassRoleContracts){
            if(info.role == role)
                return &info;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr b8 IsAutoOverrideMethod(const ClassRoleKind::Enum role, const MStringView methodName)noexcept{
        for(const AutoOverrideMethodInfo& info : s_AutoOverrideMethods){
            if(info.role == role && info.methodName == methodName)
                return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsClassRoleTypeNameMethod(const ClassRoleKind::Enum role, const MStringView methodName)noexcept{
        const ClassRoleContractInfo* info = FindClassRoleContract(role);
        return info && !info->typeNameStaticMethod.empty() && info->typeNameStaticMethod == methodName;
    }

    [[nodiscard]] static constexpr b8 IsClassRoleTypeNameStaticField(const ClassRoleKind::Enum role, const MStringView fieldName)noexcept{
        const ClassRoleContractInfo* info = FindClassRoleContract(role);
        return info && !info->typeNameStaticField.empty() && info->typeNameStaticField == fieldName;
    }

    [[nodiscard]] static constexpr b8 IsClassRoleTypeTextStaticField(const ClassRoleKind::Enum role, const MStringView fieldName)noexcept{
        const ClassRoleContractInfo* info = FindClassRoleContract(role);
        return info && !info->typeTextStaticField.empty() && info->typeTextStaticField == fieldName;
    }

    template<typename EmitFn>
    static void ForEachPreambleHeader(const PreambleHeaderGroup::Enum group, EmitFn&& emit){
        for(const PreambleHeaderInfo& entry : s_PreambleHeaders){
            if(entry.group == group || (group == PreambleHeaderGroup::SourceDefault && (entry.group == PreambleHeaderGroup::HeaderDiagnostic || entry.group == PreambleHeaderGroup::HeaderTaskScope)))
                emit(entry.headerText);
        }
    }

    [[nodiscard]] static constexpr MStringView FindGpuRuntimeDescriptorQualifiedName(const MStringView baseName)noexcept{
        struct Entry{ MStringView base; MStringView qual; };
        constexpr Array<Entry, 8u> s_Descriptors = {{
            { "RenderState", "::NWB::Core::RenderState" },
            { "FramebufferInfo", "::NWB::Core::FramebufferInfo" },
            { "GraphicsPipelineDesc", "::NWB::Core::GraphicsPipelineDesc" },
            { "MeshletPipelineDesc", "::NWB::Core::MeshletPipelineDesc" },
            { "ShaderSpecialization", "::NWB::Core::ShaderSpecialization" },
            { "VertexAttributeDesc", "::NWB::Core::VertexAttributeDesc" },
            { "GpuRayTracingPipelineStateConfig", "::GpuRayTracingPipelineStateConfig" },
            { "GpuResourceBindings", "::GpuResourceBindings" },
        }};
        for(const Entry& e : s_Descriptors){
            if(e.base == baseName)
                return e.qual;
        }
        return {};
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

