// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "rhi/shader.h"

#include <global/binary.h>
#include <global/expected.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SpirvEntryPointLookupResult{
    enum Enum : u8{
        NotFound,
        InvalidSpirv,
    };
};


struct SpirvShaderFeatures{
    b8 shaderFloat64 = false;
    b8 shaderInt8 = false;
    b8 storageBuffer8BitAccess = false;
    b8 uniformAndStorageBuffer8BitAccess = false;
    b8 uniformAndStorageBuffer16BitAccess = false;
    b8 storagePushConstant8 = false;
    b8 storagePushConstant16 = false;


    [[nodiscard]] AStringView missingFrom(const SpirvShaderFeatures& enabled)const noexcept;
};


[[nodiscard]] b8 IsValidSpirvModuleWords(Span<const u32> words)noexcept;
[[nodiscard]] b8 ValidateAndNormalizeSpirvModule(Span<u32> words, SpirvShaderFeatures& required)noexcept;

[[nodiscard]] Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveSpirvEntryPointName(Span<const u32> words, AStringView entryName, ShaderType::Mask shaderType)noexcept;

[[nodiscard]] Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveSpirvEntryPointName(BinaryByteView bytecode, AStringView entryName, ShaderType::Mask shaderType)noexcept;

[[nodiscard]] inline Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveSpirvEntryPointName(const Span<const u8> bytecode, const AStringView entryName, const ShaderType::Mask shaderType)noexcept{
    return ResolveSpirvEntryPointName(BinaryByteView{ bytecode.data(), bytecode.size() }, entryName, shaderType);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

