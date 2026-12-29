// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/global.h>
#include <core/assets/module.h>

#include <core/common/binary_update.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using AssetGatherMergeFunction = b8 (*)(const Name& virtualPath, Span<const u8> incomingPayload, Alloc::ScratchArena& scratchArena, AssetBytes& existingPayload);

template<auto Merge>
[[nodiscard]] b8 InvokeAssetGatherMerge(const Name& path, const Span<const u8> incoming, Alloc::ScratchArena& scratch, AssetBytes& output){
    BinaryUpdateContext context{ output, scratch };
    return Merge(path, BinaryByteView{ incoming.data(), incoming.size() }, context);
}


class AssetGatherMergeAutoRegistrar final{
public:
    explicit AssetGatherMergeAutoRegistrar(AssetGatherMergeFunction function);
};


[[nodiscard]] AssetGatherMergeFunction QueryAutoCollectedAssetGatherMerge(Alloc::ScratchArena& scratchArena);

#define NWB_REGISTER_ASSET_GATHER_MERGE(mergeFn) \
    static ::NWB::Core::Assets::AssetGatherMergeAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbAssetGatherMergeRegistrar_)( \
        &::NWB::Core::Assets::InvokeAssetGatherMerge<&mergeFn> \
    );


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

