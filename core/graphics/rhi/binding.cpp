// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "binding.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


DescriptorWriteItem DescriptorWriteItem::Base(void* const resourceHandle, const u32 slot, const ResourceType::Enum type, const Format::Enum format, const TextureDimension::Enum dimension)noexcept{
    DescriptorWriteItem result;
    result.slot = slot;
    result.arrayElement = 0;
    result.type = type;
    result.resourceHandle = resourceHandle;
    result.format = format;
    result.dimension = dimension;
    result.rawData[0] = 0;
    result.rawData[1] = 0;
    result.reserved = 0;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::TextureSrv(Texture* const texture, const u32 slot, const Format::Enum format, const TextureSubresourceSet subresources, const TextureDimension::Enum dimension)noexcept{
    DescriptorWriteItem result = Base(texture, slot, ResourceType::TextureSrv, format, dimension);
    result.subresources = subresources;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::TextureUav(
    Texture* const texture,
    const u32 slot,
    const Format::Enum format,
    const TextureSubresourceSet subresources,
    const TextureDimension::Enum dimension
)noexcept{
    DescriptorWriteItem result = Base(texture, slot, ResourceType::TextureUav, format, dimension);
    result.subresources = subresources;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::TypedBufferSrv(Buffer* const buffer, const u32 slot, const Format::Enum format, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::TypedBufferSrv, format, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::TypedBufferUav(Buffer* const buffer, const u32 slot, const Format::Enum format, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::TypedBufferUav, format, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::ConstantBuffer(Buffer* const buffer, const u32 slot, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::ConstantBuffer, Format::UNKNOWN, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::StructuredBufferSrv(Buffer* const buffer, const u32 slot, const Format::Enum format, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::StructuredBufferSrv, format, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::StructuredBufferUav(Buffer* const buffer, const u32 slot, const Format::Enum format, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::StructuredBufferUav, format, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::RawBufferSrv(Buffer* const buffer, const u32 slot, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::RawBufferSrv, Format::UNKNOWN, TextureDimension::Unknown);
    result.range = range;
    return result;
}

DescriptorWriteItem DescriptorWriteItem::RawBufferUav(Buffer* const buffer, const u32 slot, const BufferRange range)noexcept{
    DescriptorWriteItem result = Base(buffer, slot, ResourceType::RawBufferUav, Format::UNKNOWN, TextureDimension::Unknown);
    result.range = range;
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

