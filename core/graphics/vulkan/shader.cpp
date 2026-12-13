// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "backend.h"
#include "arena_names.h"

#include <core/common/log.h>
#include <core/graphics/spirv_entry_point.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vulkan_shader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 IsValidSpirvBytecodeShape(const void* binary, const usize binarySize)noexcept{
    return binary && binarySize != 0u && (binarySize & s_SpirvWordAlignmentMask) == 0u;
}

void PreserveFloat16RoundingNoContraction(Vector<u32, Alloc::GlobalArena>& words, Alloc::GlobalArena& arena){
    constexpr usize s_SpirvHeaderWords = 5u;
    if(words.size() <= s_SpirvHeaderWords)
        return;

    const u32 bound = words[3u];
    if(bound == 0u)
        return;

    b8 hasFloat16Capability = false;
    for(usize i = s_SpirvHeaderWords; i < words.size(); ){
        const u16 op = static_cast<u16>(words[i] & 0xFFFFu);
        const u16 cnt = static_cast<u16>(words[i] >> 16u);
        if(cnt == 0u || i + cnt > words.size())
            return;
        if(op != 17u)
            break;
        if(cnt >= 2u && words[i + 1u] == 9u){
            hasFloat16Capability = true;
            break;
        }
        i += cnt;
    }
    if(!hasFloat16Capability)
        return;

    usize insertOffset = 0u;
    u32 glslExtInstId = 0u;
    Vector<u8, Alloc::GlobalArena> idFlags(bound, 0u, arena);

    for(usize i = s_SpirvHeaderWords; i < words.size(); ){
        const u16 op = static_cast<u16>(words[i] & 0xFFFFu);
        const u16 cnt = static_cast<u16>(words[i] >> 16u);
        if(cnt == 0u || i + cnt > words.size())
            return;

        if(insertOffset == 0u && (op == 1u || (op >= 19u && op <= 46u) || (op >= 48u && op <= 52u) || op == 54u || op == 59u || op == 4417u || op == 4418u))
            insertOffset = i;

        if(op == 11u && cnt >= 6u){
            const char* const extName = reinterpret_cast<const char*>(&words[i + 2u]);
            if(AStringView(extName, 12u) == "GLSL.std.450" && extName[12u] == '\0')
                glslExtInstId = words[i + 1u];
        }
        else if(op == 22u && cnt >= 3u && words[i + 1u] < bound && words[i + 2u] == 16u){
            idFlags[words[i + 1u]] |= 1u;
        }
        else if(op == 23u && cnt >= 4u && words[i + 1u] < bound && words[i + 2u] < bound && (idFlags[words[i + 2u]] & 1u) != 0u){
            idFlags[words[i + 1u]] |= 1u;
        }
        else if(op == 71u && cnt >= 3u && words[i + 1u] < bound && words[i + 2u] == 42u){
            idFlags[words[i + 1u]] |= 2u;
        }
        else if(
            ((op == 129u || op == 131u || op == 133u || op == 136u || op == 148u) && cnt >= 4u)
            || (op == 12u && cnt >= 5u && glslExtInstId != 0u && words[i + 3u] == glslExtInstId && words[i + 4u] == 50u)
        ){
            const u32 resId = words[i + 2u];
            if(resId < bound){
                idFlags[resId] |= 4u;
                if(words[i + 1u] < bound && (idFlags[words[i + 1u]] & 1u) != 0u)
                    idFlags[resId] |= 8u;
            }
        }
        else if(op == 115u && cnt >= 4u && words[i + 1u] < bound && (idFlags[words[i + 1u]] & 1u) != 0u){
            if(words[i + 2u] < bound)
                idFlags[words[i + 2u]] |= 12u;
            if(words[i + 3u] < bound)
                idFlags[words[i + 3u]] |= 8u;
        }

        i += cnt;
    }

    if(insertOffset == 0u)
        return;

    usize targetCount = 0u;
    for(u32 tid = 1u; tid < bound; ++tid){
        if((idFlags[tid] & 14u) == 12u)
            ++targetCount;
    }
    if(targetCount == 0u)
        return;

    Vector<u32, Alloc::GlobalArena> updatedWords(arena);
    updatedWords.reserve(words.size() + targetCount * 3u);
    updatedWords.insert(updatedWords.end(), words.begin(), words.begin() + static_cast<isize>(insertOffset));
    for(u32 tid = 1u; tid < bound; ++tid){
        if((idFlags[tid] & 14u) == 12u){
            updatedWords.push_back((3u << 16u) | 71u);
            updatedWords.push_back(tid);
            updatedWords.push_back(42u);
        }
    }
    updatedWords.insert(updatedWords.end(), words.begin() + static_cast<isize>(insertOffset), words.end());
    words = Move(updatedWords);
}

[[nodiscard]] Expected<Vector<u32, Alloc::GlobalArena>> BuildValidatedSpirvWords(const void* binary, const usize binarySize, Alloc::GlobalArena& arena){
    Vector<u32, Alloc::GlobalArena> words(arena);

    if(!IsValidSpirvBytecodeShape(binary, binarySize))
        return MakeUnexpected(Failure{});

    const usize wordCount = binarySize / sizeof(u32);
    words.resize(wordCount);
    FOUNDATION_MEMCPY(words.data(), binarySize, binary, binarySize);

    if(!ValidateAndNormalizeSpirvStorageAccess(words)){
        return MakeUnexpected(Failure{});
    }

    PreserveFloat16RoundingNoContraction(words, arena);

    return words;
}

[[nodiscard]] inline usize SpirvByteSize(const Span<const u32> words)noexcept{
    return words.size() * sizeof(u32);
}

inline Expected<AStringView, SpirvEntryPointLookupResult::Enum> ResolveShaderEntryPoint(const Span<const u32> words, const AStringView entryName, const ShaderType::Mask shaderType, const AStringView errorContext){
    const auto lookupResult = ResolveSpirvEntryPointName(words, entryName, shaderType);
    if(lookupResult)
        return lookupResult;

    switch(lookupResult.error()){

    case SpirvEntryPointLookupResult::NotFound:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Shader entry point '{}' (stage=0x{:x}) was not found in SPIR-V for {}"), ConvertString(entryName), static_cast<u32>(shaderType), ConvertString(errorContext));
        return MakeUnexpected(lookupResult.error());

    case SpirvEntryPointLookupResult::InvalidSpirv:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Invalid SPIR-V while resolving shader entry point '{}' (stage=0x{:x}) for {}"), ConvertString(entryName), static_cast<u32>(shaderType), ConvertString(errorContext));
        return MakeUnexpected(lookupResult.error());

    }

    return MakeUnexpected(lookupResult.error());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Shader::Shader(const VulkanContext& context)noexcept
    : RefCounter<GraphicsResource>(context.cpuScheduler)
    , m_spirvWords(context.objectArena)
    , m_specializationEntries(context.objectArena)
    , m_specializationData(context.objectArena)
    , m_context(context)
{}

Shader::~Shader()noexcept{
    if(m_shaderModule != VK_NULL_HANDLE){
        m_context.deviceDispatch.vkDestroyShaderModule(m_context.device, m_shaderModule, m_context.allocationCallbacks);
        m_shaderModule = VK_NULL_HANDLE;
    }
}

VkSpecializationInfo Shader::makeSpecializationInfo()const noexcept{
    VkSpecializationInfo specInfo{};
    specInfo.mapEntryCount = static_cast<u32>(m_specializationEntries.size());
    specInfo.pMapEntries = m_specializationEntries.data();
    specInfo.dataSize = m_specializationData.size() * sizeof(u32);
    specInfo.pData = m_specializationData.data();
    return specInfo;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<ShaderHandle> Device::createShader(const ShaderDesc& d, const void* binary, usize binarySize){
    ShaderHandle shader(NewArenaObject<Shader>(m_context.objectArena, m_context), ShaderHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!shader)
        return MakeUnexpected(Failure{});
    shader->m_desc = d;
    auto words = __hidden_vulkan_shader::BuildValidatedSpirvWords(binary, binarySize, m_context.objectArena);
    if(!words){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Invalid shader bytecode payload"));
        return MakeUnexpected(Failure{});
    }
    shader->m_spirvWords = Move(*words);

    const auto entryPointName = __hidden_vulkan_shader::ResolveShaderEntryPoint(shader->m_spirvWords, d.entryName, d.shaderType, "standalone shader");
    if(!entryPointName){
        return MakeUnexpected(Failure{});
    }
    shader->m_entryPointName = *entryPointName;
    const char* const wordBaseBytes = reinterpret_cast<const char*>(shader->m_spirvWords.data());
    FOUNDATION_ASSERT(shader->m_entryPointName.data() >= wordBaseBytes && shader->m_entryPointName.data() < wordBaseBytes + __hidden_vulkan_shader::SpirvByteSize(shader->m_spirvWords));
    shader->m_entryPointByteOffset = static_cast<usize>(shader->m_entryPointName.data() - wordBaseBytes);
    shader->m_entryPointLength = shader->m_entryPointName.size();

    shader->m_desc.entryName = shader->m_entryPointName;

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = __hidden_vulkan_shader::SpirvByteSize(shader->m_spirvWords);
    createInfo.pCode = shader->m_spirvWords.data();

    const VkResult res = m_context.deviceDispatch.vkCreateShaderModule(m_context.device, &createInfo, m_context.allocationCallbacks, &shader->m_shaderModule);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader module: {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }
    return shader;
}

Expected<ShaderHandle> Device::createShaderSpecialization(Shader& baseShader, const ShaderSpecialization* constants, u32 numConstants){
    if(numConstants > 0 && !constants){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader specialization: constants are null for {} entries"), numConstants);
        return MakeUnexpected(Failure{});
    }
    if(numConstants > Limit<u32>::s_Max / sizeof(u32)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader specialization: constant count {} is too large"), numConstants);
        return MakeUnexpected(Failure{});
    }
    for(u32 i = 0; i < numConstants; ++i){
        for(u32 j = i + 1; j < numConstants; ++j){
            if(constants[i].constantID == constants[j].constantID){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader specialization: duplicate constantID {}"), constants[i].constantID);
                return MakeUnexpected(Failure{});
            }
        }
    }

    Shader& base = baseShader;
    ShaderHandle shader(NewArenaObject<Shader>(m_context.objectArena, m_context), ShaderHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!shader)
        return MakeUnexpected(Failure{});
    shader->m_desc = base.m_desc;
    FOUNDATION_ASSERT(!base.m_spirvWords.empty());
    shader->m_spirvWords = base.m_spirvWords;
    shader->m_entryPointByteOffset = base.m_entryPointByteOffset;
    shader->m_entryPointLength = base.m_entryPointLength;
    FOUNDATION_ASSERT(shader->m_entryPointByteOffset < __hidden_vulkan_shader::SpirvByteSize(shader->m_spirvWords));
    FOUNDATION_ASSERT(shader->m_entryPointLength < __hidden_vulkan_shader::SpirvByteSize(shader->m_spirvWords) - shader->m_entryPointByteOffset);
    shader->m_entryPointName = AStringView(reinterpret_cast<const char*>(shader->m_spirvWords.data()) + shader->m_entryPointByteOffset, shader->m_entryPointLength);
    FOUNDATION_ASSERT(shader->m_entryPointName.data()[shader->m_entryPointName.size()] == '\0');
    shader->m_desc.entryName = shader->m_entryPointName;

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = __hidden_vulkan_shader::SpirvByteSize(shader->m_spirvWords);
    createInfo.pCode = shader->m_spirvWords.data();

    const VkResult res = m_context.deviceDispatch.vkCreateShaderModule(m_context.device, &createInfo, m_context.allocationCallbacks, &shader->m_shaderModule);
    if(res != VK_SUCCESS){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create shader module for specialization: {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }

    if(constants && numConstants > 0){
        shader->m_specializationData.resize(numConstants);
        shader->m_specializationEntries.resize(numConstants);

        auto fillConstant = [&](usize i)noexcept{
            VkSpecializationMapEntry& entry = shader->m_specializationEntries[i];
            entry.constantID = constants[i].constantID;
            entry.offset = static_cast<u32>(i * sizeof(u32));
            entry.size = sizeof(u32);

            FOUNDATION_MEMCPY(shader->m_specializationData.data() + i, sizeof(u32), &constants[i].bits, sizeof(u32));
        };

        if(taskScheduler().isParallelEnabled() && numConstants >= s_ParallelSpecializationThreshold){
            const auto parallelWork = taskScheduler().parallelFor(static_cast<usize>(0), numConstants, fillConstant);
            if(!parallelWork){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: shader specialization rejected CPU work: {}"), static_cast<u32>(parallelWork.error()));
                return MakeUnexpected(Failure{});
            }
        }
        else{
            for(usize i = 0u; i < numConstants; ++i)
                fillConstant(i);
        }
    }

    return shader;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

