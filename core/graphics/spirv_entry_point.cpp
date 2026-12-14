// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "spirv_entry_point.h"

#include <global/bit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_spirv_entry_point{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u16 s_OpEntryPoint = 15u;
inline constexpr u16 s_OpCapability = 17u;
inline constexpr u32 s_CapabilityFloat64 = 10u;
inline constexpr u32 s_CapabilityInt8 = 39u;
inline constexpr u16 s_OpTypePointer = 32u;
inline constexpr u16 s_OpTypeForwardPointer = 39u;
inline constexpr u16 s_OpVariable = 59u;
inline constexpr u16 s_OpTypeUntypedPointerKHR = 4417u;
inline constexpr u16 s_OpUntypedVariableKHR = 4418u;
inline constexpr u32 s_StorageClassUniform = 2u;
inline constexpr u32 s_StorageClassStorageBuffer = 12u;
inline constexpr u32 s_StorageBuffer16BitAccess = 4433u;
inline constexpr u32 s_UniformAndStorageBuffer16BitAccess = 4434u;
inline constexpr u32 s_StoragePushConstant16 = 4435u;
inline constexpr u32 s_StorageBuffer8BitAccess = 4448u;
inline constexpr u32 s_UniformAndStorageBuffer8BitAccess = 4449u;
inline constexpr u32 s_StoragePushConstant8 = 4450u;
inline constexpr u32 s_SpirvMagic = 0x07230203u;
inline constexpr usize s_SpirvHeaderWords = 5u;
inline constexpr usize s_SpirvMagicWordIndex = 0u;
inline constexpr usize s_SpirvEntryPointExecutionModelWordIndex = 1u;
inline constexpr usize s_SpirvEntryPointFixedWordCount = 3u;
inline constexpr u32 s_SpirvInstructionOpcodeBitMask = 0xffffu;
inline constexpr u32 s_SpirvInstructionWordCountBitShift = 16u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SpirvExecutionModel{
    enum Enum : u32{
        Vertex = 0u,
        TessellationControl = 1u,
        TessellationEvaluation = 2u,
        Geometry = 3u,
        Fragment = 4u,
        GLCompute = 5u,
        RayGenerationKHR = 5313u,
        IntersectionKHR = 5314u,
        AnyHitKHR = 5315u,
        ClosestHitKHR = 5316u,
        MissKHR = 5317u,
        CallableKHR = 5318u,
        TaskEXT = 5364u,
        MeshEXT = 5365u,
    };
};

struct SpirvEntryPointInstruction{
    AStringView name;
    ShaderType::Mask shaderType = ShaderType::None;
};

struct SpirvWordSource{
    Span<const u32> words;


public:
    [[nodiscard]] b8 valid()const noexcept{ return words.data() != nullptr; }

    [[nodiscard]] usize size()const noexcept{ return words.size(); }

    [[nodiscard]] u32 word(const usize index)const noexcept{ return words[index]; }

    [[nodiscard]] const u8* wordBytes(const usize index)const noexcept{
        return reinterpret_cast<const u8*>(words.data() + index);
    }
};

struct SpirvByteSource{
    BinaryByteView bytecode;


public:
    [[nodiscard]] b8 valid()const noexcept{ return bytecode.data() != nullptr && bytecode.size() % sizeof(u32) == 0u; }

    [[nodiscard]] usize size()const noexcept{ return bytecode.size() / sizeof(u32); }

    [[nodiscard]] u32 word(const usize index)const noexcept{
        const u8* const bytesPtr = wordBytes(index);
        const Array<u8, sizeof(u32)> bytes = {{ bytesPtr[0u], bytesPtr[1u], bytesPtr[2u], bytesPtr[3u] }};
        return BitCast<u32>(bytes);
    }

    [[nodiscard]] const u8* wordBytes(const usize index)const noexcept{
        return bytecode.data() + index * sizeof(u32);
    }
};

[[nodiscard]] inline AStringView SpirvNameBytes(const u8* const bytes, const usize wordCount)noexcept{
    return AStringView(reinterpret_cast<const char*>(bytes), wordCount * sizeof(u32));
}

inline ShaderType::Mask ConvertExecutionModel(const u32 executionModel)noexcept{
    switch(executionModel){
    case SpirvExecutionModel::Vertex: return ShaderType::Vertex;
    case SpirvExecutionModel::TessellationControl: return ShaderType::Hull;
    case SpirvExecutionModel::TessellationEvaluation: return ShaderType::Domain;
    case SpirvExecutionModel::Geometry: return ShaderType::Geometry;
    case SpirvExecutionModel::Fragment: return ShaderType::Pixel;
    case SpirvExecutionModel::GLCompute: return ShaderType::Compute;
    case SpirvExecutionModel::RayGenerationKHR: return ShaderType::RayGeneration;
    case SpirvExecutionModel::IntersectionKHR: return ShaderType::Intersection;
    case SpirvExecutionModel::AnyHitKHR: return ShaderType::AnyHit;
    case SpirvExecutionModel::ClosestHitKHR: return ShaderType::ClosestHit;
    case SpirvExecutionModel::MissKHR: return ShaderType::Miss;
    case SpirvExecutionModel::CallableKHR: return ShaderType::Callable;
    case SpirvExecutionModel::TaskEXT: return ShaderType::Amplification;
    case SpirvExecutionModel::MeshEXT: return ShaderType::Mesh;
    default: return ShaderType::None;
    }
}

template<typename Source>
[[nodiscard]] FOUNDATION_INLINE Expected<SpirvEntryPointInstruction> DecodeEntryPointInstruction(const Source& source, const usize instructionIndex, const u16 instructionWordCount)noexcept{
    SpirvEntryPointInstruction entryPoint;

    if(instructionWordCount <= s_SpirvEntryPointFixedWordCount)
        return MakeUnexpected(Failure{});

    entryPoint.shaderType = ConvertExecutionModel(source.word(instructionIndex + s_SpirvEntryPointExecutionModelWordIndex));

    const AStringView entryPointBytes = SpirvNameBytes(source.wordBytes(instructionIndex + s_SpirvEntryPointFixedWordCount), static_cast<usize>(instructionWordCount) - s_SpirvEntryPointFixedWordCount);
    const usize entryPointLength = entryPointBytes.find('\0');
    if(entryPointLength == AStringView::npos)
        return MakeUnexpected(Failure{});

    entryPoint.name = entryPointBytes.substr(0u, entryPointLength);
    return entryPoint;
}

struct StorageAccess{
    usize capabilityEnd = s_SpirvHeaderWords;
    b8 hasUniform = false;
    b8 hasStoragePointer = false;
    b8 hasStorageVariable = false;


    template<typename Source>
    [[nodiscard]] b8 observe(const Source& source, const usize index, const u16 opcode, const u16 count)noexcept{
        if(opcode == s_OpCapability){
            if(count != 2u || index != capabilityEnd)
                return false;
            capabilityEnd += count;
        }
        else if(opcode == s_OpTypePointer || opcode == s_OpTypeForwardPointer || opcode == s_OpTypeUntypedPointerKHR){
            if(count != (opcode == s_OpTypePointer ? 4u : 3u))
                return false;
            const u32 storageClass = source.word(index + 2u);
            hasUniform |= storageClass == s_StorageClassUniform;
            hasStoragePointer |= storageClass == s_StorageClassStorageBuffer;
        }
        else if(opcode == s_OpVariable || opcode == s_OpUntypedVariableKHR){
            if(count < 4u || count > (opcode == s_OpVariable ? 5u : 6u))
                return false;
            const u32 storageClass = source.word(index + 3u);
            hasUniform |= storageClass == s_StorageClassUniform;
            hasStorageVariable |= storageClass == s_StorageClassStorageBuffer;
        }
        return true;
    }

    [[nodiscard]] SpirvShaderFeatures normalize(const Span<u32> words)const noexcept{
        // Slang can request uniform access for storage buffers. Any Uniform pointer or variable keeps the original requirements.
        const b8 storageOnly = !hasUniform && hasStoragePointer && hasStorageVariable;
        SpirvShaderFeatures required;
        for(usize i = s_SpirvHeaderWords + 1u; i < capabilityEnd; i += 2u){
            u32& capability = words[i];
            if(storageOnly && capability == s_UniformAndStorageBuffer16BitAccess)
                capability = s_StorageBuffer16BitAccess;
            else if(storageOnly && capability == s_UniformAndStorageBuffer8BitAccess)
                capability = s_StorageBuffer8BitAccess;

            switch(capability){
            case s_CapabilityFloat64: required.shaderFloat64 = true; break;
            case s_CapabilityInt8: required.shaderInt8 = true; break;
            case s_StorageBuffer8BitAccess: required.storageBuffer8BitAccess = true; break;
            case s_UniformAndStorageBuffer8BitAccess: required.uniformAndStorageBuffer8BitAccess = true; break;
            case s_UniformAndStorageBuffer16BitAccess: required.uniformAndStorageBuffer16BitAccess = true; break;
            case s_StoragePushConstant8: required.storagePushConstant8 = true; break;
            case s_StoragePushConstant16: required.storagePushConstant16 = true; break;
            default: break;
            }
        }
        return required;
    }
};

template<typename Source, typename EntryPointCallback>
[[nodiscard]] FOUNDATION_INLINE b8 ScanSpirvEntryPoints(
    const Source& source,
    EntryPointCallback entryPointCallback,
    StorageAccess* const storageAccess = nullptr
)noexcept(noexcept(entryPointCallback(*static_cast<SpirvEntryPointInstruction*>(nullptr))) && IsNothrowDestructible_V<EntryPointCallback>){
    const usize wordCount = source.size();
    if(!source.valid() || wordCount < s_SpirvHeaderWords)
        return false;

    if(source.word(s_SpirvMagicWordIndex) != s_SpirvMagic)
        return false;

    for(usize instructionIndex = s_SpirvHeaderWords; instructionIndex < wordCount; ){
        const u32 instruction = source.word(instructionIndex);
        const u16 opcode = static_cast<u16>(instruction & s_SpirvInstructionOpcodeBitMask);
        const u16 instructionWordCount = static_cast<u16>(instruction >> s_SpirvInstructionWordCountBitShift);
        if(instructionWordCount == 0)
            return false;

        if(static_cast<usize>(instructionWordCount) > wordCount - instructionIndex)
            return false;

        if(storageAccess && !storageAccess->observe(source, instructionIndex, opcode, instructionWordCount))
            return false;

        if(opcode == s_OpEntryPoint){
            const auto entryPoint = DecodeEntryPointInstruction(source, instructionIndex, instructionWordCount);
            if(!entryPoint)
                return false;

            entryPointCallback(*entryPoint);
        }

        instructionIndex += instructionWordCount;
    }

    return true;
}

template<typename Source>
[[nodiscard]] FOUNDATION_INLINE Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveEntryPointName(const Source& source, const AStringView entryName, const ShaderType::Mask shaderType)noexcept{
    AStringView entryPointName;

    if(entryName.empty() || shaderType == ShaderType::None)
        return MakeUnexpected(SpirvEntryPointLookupResult::NotFound);

    b8 found = false;
    const b8 validModule = ScanSpirvEntryPoints(source, [&](const SpirvEntryPointInstruction& entryPoint)noexcept{
        if(found || entryPoint.shaderType == ShaderType::None || entryPoint.shaderType != shaderType || entryPoint.name != entryName)
            return;

        entryPointName = entryPoint.name;
        found = true;
    });
    if(!validModule)
        return MakeUnexpected(SpirvEntryPointLookupResult::InvalidSpirv);
    if(!found)
        return MakeUnexpected(SpirvEntryPointLookupResult::NotFound);

    return entryPointName;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AStringView SpirvShaderFeatures::missingFrom(const SpirvShaderFeatures& enabled)const noexcept{
    if(shaderFloat64 && !enabled.shaderFloat64)
        return "shaderFloat64";
    if(shaderInt8 && !enabled.shaderInt8)
        return "shaderInt8";
    if(storageBuffer8BitAccess && !enabled.storageBuffer8BitAccess)
        return "storageBuffer8BitAccess";
    if(uniformAndStorageBuffer8BitAccess && !enabled.uniformAndStorageBuffer8BitAccess)
        return "uniformAndStorageBuffer8BitAccess";
    if(uniformAndStorageBuffer16BitAccess && !enabled.uniformAndStorageBuffer16BitAccess)
        return "uniformAndStorageBuffer16BitAccess";
    if(storagePushConstant8 && !enabled.storagePushConstant8)
        return "storagePushConstant8";
    if(storagePushConstant16 && !enabled.storagePushConstant16)
        return "storagePushConstant16";
    return {};
}

b8 ValidateAndNormalizeSpirvModule(const Span<u32> words, SpirvShaderFeatures& required)noexcept{
    __hidden_spirv_entry_point::StorageAccess access;
    b8 hasEntryPoint = false;
    if(!__hidden_spirv_entry_point::ScanSpirvEntryPoints(
        __hidden_spirv_entry_point::SpirvWordSource{ words },
        [&](const __hidden_spirv_entry_point::SpirvEntryPointInstruction&)noexcept{ hasEntryPoint = true; },
        &access
    ))
        return false;
    if(!hasEntryPoint || words[3u] == 0u || words[4u] != 0u)
        return false;
    required = access.normalize(words);
    return true;
}

b8 IsValidSpirvModuleWords(const Span<const u32> words)noexcept{
    return __hidden_spirv_entry_point::ScanSpirvEntryPoints(__hidden_spirv_entry_point::SpirvWordSource{ words }, [](const __hidden_spirv_entry_point::SpirvEntryPointInstruction&)noexcept{});
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveSpirvEntryPointName(const Span<const u32> words, const AStringView entryName, const ShaderType::Mask shaderType)noexcept{
    return __hidden_spirv_entry_point::ResolveEntryPointName(__hidden_spirv_entry_point::SpirvWordSource{ words }, entryName, shaderType);
}

Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveSpirvEntryPointName(const BinaryByteView bytecode, const AStringView entryName, const ShaderType::Mask shaderType)noexcept{
    if(
        bytecode.data() != nullptr
        && (bytecode.size() % sizeof(u32)) == 0u
        && (reinterpret_cast<usize>(bytecode.data()) % alignof(u32)) == 0u
    ){
        const Span<const u32> alignedWords(reinterpret_cast<const u32*>(bytecode.data()), bytecode.size() / sizeof(u32));
        return __hidden_spirv_entry_point::ResolveEntryPointName(__hidden_spirv_entry_point::SpirvWordSource{ alignedWords }, entryName, shaderType);
    }
    return __hidden_spirv_entry_point::ResolveEntryPointName(__hidden_spirv_entry_point::SpirvByteSource{ bytecode }, entryName, shaderType);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

