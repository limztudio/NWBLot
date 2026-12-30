// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "gpu_launch_emitter.h"
#include "../codegen_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_gpu_launch_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Target{
    enum Enum : u8{ Kernel, Compute, Graphics, Mesh, RayTracing };
};

namespace DispatchMode{
    enum Enum : u8{ Direct, Indirect, Elements };
};

struct Argument{
    MStringView name;
    MStringView type;

    constexpr Argument(const char* const argumentName, const MStringView argumentType = "::u32")noexcept
        : name(argumentName)
        , type(argumentType)
    {}
};

struct Launch{
    Target::Enum target;
    MStringView name;
    MStringView command;
    Span<const Argument> arguments;
    u8 checkedDimensions = 0u;
    DispatchMode::Enum mode = DispatchMode::Direct;
};

static constexpr Argument s_Counts[] = { "__adhd_countX", "__adhd_countY", "__adhd_countZ" };
static constexpr Argument s_Groups[] = { "__adhd_groupX", "__adhd_groupY", "__adhd_groupZ" };
static constexpr Argument s_IndirectOffset[] = { "__adhd_byteOffset" };
static constexpr Argument s_IndirectDraw[] = { "__adhd_byteOffset", "__adhd_drawCount" };


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void EmitArguments(MString& out, const Span<const Argument> names, const b8 withTypes, const MStringView tail, const MStringView indirect = {}){
    if(!indirect.empty()){
        if(withTypes)
            out.append("const __adhd_IndirectBufferT& ");
        out.append(indirect).append(", ");
    }
    for(usize i = 0u; i < names.size(); ++i){
        if(i > 0u)
            out.append(", ");
        if(withTypes)
            out.append("const ").append(names[i].type).push_back(' ');
        out.append(names[i].name);
    }
    if(!tail.empty())
        out.append(", ").append(tail);
}

void EmitVariantArgs(MString& out, const Span<const MString> variants, const b8 withTypes){
    for(usize i = 0u; i < variants.size(); ++i){
        if(i > 0u)
            out.append(", ");
        if(withTypes)
            out.append("const ").append(variants[i]).push_back(' ');
        out.append("__adhd_v");
        AppendUnsignedDecimal(out, static_cast<u32>(i));
    }
}

void EmitOverloads(MString& out, const GpuLaunchEmitter& emitter, const Launch& launch, const b8 graph){
    const MStringView target = graph ? "__adhd_GraphPassT" : "__adhd_CommandListT";
    const MStringView arg = graph ? "__adhd_pass" : "__adhd_cmd";
    const MStringView prefix = graph ? "Graph" : "";
    const MStringView indirect = launch.mode == DispatchMode::Indirect ? "__adhd_indirectBuffer" : "";
    const auto emitOverload = [&](const b8 typed, const b8 specialized){
        if(typed || specialized)
            out.append("\r\n");
        out.append("    template<typename ").append(target);
        if(launch.mode == DispatchMode::Indirect)
            out.append(", typename __adhd_IndirectBufferT");
        out.append(">\r\n    static ").append(graph ? "auto " : "::b8 ").append(prefix).append(launch.name).append("(").append(target).append("& ").append(arg).append(", ");
        if(typed){
            EmitVariantArgs(out, emitter.variants, true);
            out.append(", ");
        }
        if(specialized)
            out.append("const SpecConstants& __adhd_spec, ");
        EmitArguments(out, launch.arguments, true, emitter.typedParams, indirect);
        out.append("){\r\n");
        if(specialized){
            out.append("        auto __adhd_specs = BuildSpecializations<::NWB::Core::ShaderSpecialization>(__adhd_spec);\r\n");
            out.append("        [[maybe_unused]] auto __adhd_specGuard = ").append(arg).append(".pushSpecializations(::Span<::NWB::Core::ShaderSpecialization>(__adhd_specs.data(), __adhd_specs.size()));\r\n");
        }
        out.append("        return ").append(prefix).append(launch.name).append("Variant(").append(arg).append(", ");
        if(typed){
            out.append("VariantName(");
            EmitVariantArgs(out, emitter.variants, false);
            out.push_back(')');
        }
        else
            out.append("::StringView(\"default\")");
        out.append(", ");
        EmitArguments(out, launch.arguments, false, emitter.params, indirect);
        out.append(");\r\n    }\r\n");
    };
    emitOverload(false, false);
    if(!emitter.variants.empty())
        emitOverload(true, false);
    if(emitter.hasSpecConsts){
        emitOverload(false, true);
        if(!emitter.variants.empty())
            emitOverload(true, true);
    }
}

void EmitDispatch(MString& out, const Launch& launch){
    const b8 kernel = launch.target == Target::Kernel;
    const Span<const Argument> groups = s_Groups;
    if(launch.mode == DispatchMode::Elements){
        static constexpr char s_Axes[] = { 'X', 'Y', 'Z' };
        for(usize i = 0u; i < groups.size(); ++i){
            if(i < launch.arguments.size()){
                out.append("const ::u32 ").append(groups[i].name).append(" = ::DivideUp(").append(launch.arguments[i].name);
                out.append(kernel ? ", s_ThreadGroupSize" : ", s_ComputeThreadGroupSize").push_back(s_Axes[i]);
                out.append(");");
            }
            else
                out.append("constexpr ::u32 ").append(groups[i].name).append(" = 1u;");
            out.append(kernel ? "\r\n        " : " ");
        }
    }
    out.append("__adhd_cmd.").append(launch.command).push_back('(');
    if(launch.mode == DispatchMode::Elements)
        EmitArguments(out, groups, false, {});
    else{
        EmitArguments(out, launch.arguments, false, {}, launch.mode == DispatchMode::Indirect ? "__adhd_indirect" : "");
        if(kernel && launch.mode != DispatchMode::Indirect){
            for(usize i = launch.arguments.size(); i < groups.size(); ++i)
                out.append(", 1u");
        }
    }
    out.append(");\r\n");
}

void EmitCommandBody(MString& out, const GpuLaunchEmitter& emitter, const Launch& launch){
    if(launch.checkedDimensions > 0u){
        out.append("        if(");
        for(u8 i = 0u; i < launch.checkedDimensions; ++i){
            if(i > 0u)
                out.append(" || ");
            out.append(launch.arguments[i].name).append(" == 0u");
        }
        out.append(launch.target == Target::Kernel ? ")\r\n            return true;\r\n" : ") return true;\r\n");
    }
    if(launch.mode == DispatchMode::Indirect){
        out.append("        const auto __adhd_indirect = __adhd_cmd.declareKernelResourcesWithIndirect(CollectResources(").append(emitter.resources).append("), __adhd_indirectBuffer);\r\n");
    }
    else if(!emitter.resources.empty())
        out.append("        __adhd_cmd.declareKernelResources(CollectResources(").append(emitter.resources).append("));\r\n");

    switch(launch.target){
    case Target::Kernel:
        out.append("        __adhd_cmd.bindKernel(s_ShaderAssetId, __adhd_variantName, s_WaveSize);\r\n");
        break;
    case Target::Compute:
        out.append("        __adhd_cmd.bindKernel(s_ComputeShaderAssetId, __adhd_variantName, s_ComputeWaveSize);\r\n");
        break;
    case Target::Graphics:
        out.append("        __adhd_cmd.template bindDeclaredGraphicsPipeline<SelfT>(__adhd_variantName);\r\n");
        break;
    case Target::Mesh:
        out.append("        __adhd_cmd.template bindDeclaredMeshletPipeline<SelfT>(__adhd_variantName);\r\n");
        break;
    case Target::RayTracing:
        out.append("        __adhd_cmd.template bindDeclaredRayTracingPipeline<SelfT>(__adhd_variantName);\r\n");
        break;
    }
    out.append("        if(!__adhd_cmd.lastBindSucceeded() || __adhd_cmd.hasCommandRecordingFailed())\r\n            return false;\r\n");
    if(launch.target == Target::Kernel){
        out.append("        const auto __adhd_params = Pack(");
        static constexpr Argument s_Wildcards[] = { "0xffffffffu", "0xffffffffu", "0xffffffffu" };
        EmitArguments(out, { launch.mode == DispatchMode::Elements ? s_Counts : s_Wildcards, emitter.kernelDim }, false, emitter.params);
        out.append(");\r\n");
        GpuLaunchEmitter::EmitBindPushConstants(out);
    }
    else if(!emitter.params.empty())
        out.append("        BindPushConstants(__adhd_cmd, ").append(emitter.params).append(");\r\n");
    out.append("        ");
    EmitDispatch(out, launch);
    out.append("        return __adhd_cmd.lastBindSucceeded() && !__adhd_cmd.hasCommandRecordingFailed();\r\n");
}

void EmitLaunch(MString& out, const GpuLaunchEmitter& emitter, const Launch& launch){
    const b8 kernel = launch.target == Target::Kernel;
    const auto emitFamily = [&](const b8 graph){
        if(kernel && (graph || launch.mode != DispatchMode::Elements))
            out.append("\r\n");
        if(!emitter.synthetic)
            out.append("private:\r\n");
        out.append(graph ? "    template<typename __adhd_GraphPassT" : "    template<typename __adhd_CommandListT");
        if(launch.mode == DispatchMode::Indirect)
            out.append(", typename __adhd_IndirectBufferT");
        out.append(graph ? ">\r\n    static auto Graph" : ">\r\n    static ::b8 ");
        out.append(launch.name).append("Variant(").append(graph ? "__adhd_GraphPassT& __adhd_pass" : "__adhd_CommandListT& __adhd_cmd").append(", const ::StringView __adhd_variantName, ");
        EmitArguments(out, launch.arguments, true, emitter.typedParams, launch.mode == DispatchMode::Indirect ? "__adhd_indirectBuffer" : "");
        out.append("){\r\n");
        if(graph){
            out.append(launch.mode == DispatchMode::Indirect ? "        return __adhd_pass.submitWithIndirect(CollectResources(" : "        return __adhd_pass.submit(CollectResources(");
            out.append(emitter.resources).append("), ");
            if(launch.mode == DispatchMode::Indirect)
                out.append("__adhd_indirectBuffer, ");
            out.append("__adhd_variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant");
            if(launch.mode == DispatchMode::Indirect)
                out.append(", const auto& __adhd_indirect");
            out.append("){\r\n            ").append(launch.name).append("Variant(__adhd_cmd, __adhd_variant, ");
            EmitArguments(out, launch.arguments, false, emitter.params, launch.mode == DispatchMode::Indirect ? "__adhd_indirect" : "");
            out.append(");\r\n        });\r\n");
        }
        else
            EmitCommandBody(out, emitter, launch);
        out.append("    }\r\n");
        if(graph || !kernel)
            out.append("\r\n");
        if(!emitter.synthetic)
            out.append("public:\r\n");
        if(kernel && !graph)
            out.append("\r\n");
        EmitOverloads(out, emitter, launch, graph);
        if(!kernel)
            out.append("\r\n");
    };
    emitFamily(false);
    emitFamily(true);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuLaunchEmitter::EmitBindPushConstants(MString& out){
    out.append("        if constexpr (s_UsesParamSpill){\r\n");
    out.append("            const auto __adhd_spill = __adhd_cmd.uploadKernelParams(__adhd_params);\r\n");
    out.append("            __adhd_cmd.setPushConstants(__adhd_spill);\r\n");
    out.append("        }\r\n");
    out.append("        else{\r\n");
    out.append("            __adhd_cmd.setPushConstants(__adhd_params);\r\n");
    out.append("        }\r\n");
}

void GpuLaunchEmitter::emitKernelPackArgs(MString& out)const{
    __hidden_adhd_gpu_launch_emitter::EmitArguments(out, { __hidden_adhd_gpu_launch_emitter::s_Counts, kernelDim }, true, typedParams);
}

void GpuLaunchEmitter::emitKernel(MString& out)const{
    using namespace __hidden_adhd_gpu_launch_emitter;
    EmitLaunch(out, *this, { Target::Kernel, "Dispatch", "dispatch", { s_Counts, kernelDim }, kernelDim, DispatchMode::Elements });
    EmitLaunch(out, *this, { Target::Kernel, "DispatchIndirect", "dispatchIndirect", s_IndirectOffset, 0u, DispatchMode::Indirect });
    EmitLaunch(out, *this, { Target::Kernel, "DispatchGroups", "dispatch", { s_Groups, kernelDim }, kernelDim });
}

void GpuLaunchEmitter::emitGraphics(MString& out)const{
    using namespace __hidden_adhd_gpu_launch_emitter;
    static constexpr Argument s_Draw[] = { "__adhd_vertexCount", "__adhd_instanceCount", "__adhd_startVertex", "__adhd_startInstance" };
    static constexpr Argument s_DrawIndexed[] = { "__adhd_indexCount", "__adhd_instanceCount", "__adhd_startIndex", { "__adhd_baseVertex", "::i32" }, "__adhd_startInstance" };
    EmitLaunch(out, *this, { Target::Graphics, "Draw", "draw", s_Draw, 2u });
    EmitLaunch(out, *this, { Target::Graphics, "DrawIndexed", "drawIndexed", s_DrawIndexed, 2u });
    EmitLaunch(out, *this, { Target::Graphics, "DrawIndirect", "drawIndirect", s_IndirectDraw, 0u, DispatchMode::Indirect });
    EmitLaunch(out, *this, { Target::Graphics, "DrawIndexedIndirect", "drawIndexedIndirect", s_IndirectDraw, 0u, DispatchMode::Indirect });
}

void GpuLaunchEmitter::emitMesh(MString& out)const{
    using namespace __hidden_adhd_gpu_launch_emitter;
    EmitLaunch(out, *this, { Target::Mesh, "DispatchMesh", "dispatchMesh", s_Groups, 3u });
    EmitLaunch(out, *this, { Target::Mesh, "DispatchMeshIndirect", "dispatchMeshIndirect", s_IndirectDraw, 0u, DispatchMode::Indirect });
}

void GpuLaunchEmitter::emitRayTracing(MString& out)const{
    using namespace __hidden_adhd_gpu_launch_emitter;
    static constexpr Argument s_Rays[] = { "__adhd_width", "__adhd_height", "__adhd_depth" };
    EmitLaunch(out, *this, { Target::RayTracing, "DispatchRays", "dispatchRays", s_Rays, 3u });
    EmitLaunch(out, *this, { Target::RayTracing, "DispatchRaysIndirect", "dispatchRaysIndirect", s_IndirectOffset, 0u, DispatchMode::Indirect });
}

void GpuLaunchEmitter::emitCompute(MString& out, const u8 dim)const{
    using namespace __hidden_adhd_gpu_launch_emitter;
    EmitLaunch(out, *this, { Target::Compute, "Dispatch", "dispatch", { s_Counts, dim }, dim, DispatchMode::Elements });
    EmitLaunch(out, *this, { Target::Compute, "DispatchGroups", "dispatch", s_Groups, 3u });
    EmitLaunch(out, *this, { Target::Compute, "DispatchIndirect", "dispatchIndirect", s_IndirectOffset, 0u, DispatchMode::Indirect });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

