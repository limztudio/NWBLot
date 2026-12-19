// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "filesystem_registry.h"

#include "arena_names.h"

#include <core/assets/arena_names.h>
#include <core/common/log.h>

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gather_filesystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Entry{
    ACompactString name;
    AssetFilesystemPublisher publisher;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static auto& Registry(){
    return QueryAssetAutoRegistrationQueue<Entry, AssetsVolumeArenaScope::s_GatherFilesystemQueueArena>();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GatherFilesystemRegistration::GatherFilesystemRegistration(const AStringView name, const AssetFilesystemPublisher publisher){
    __hidden_gather_filesystem::Entry entry;
    if(!publisher || name.empty() || !entry.name.assign(name))
        return;
    entry.publisher = publisher;
    __hidden_gather_filesystem::Registry().appendUnique(entry, [](const auto& lhs, const auto& rhs){ return lhs.name == rhs.name && lhs.publisher == rhs.publisher; });
}

Expected<AssetFilesystemPublisher> ResolveGatherFilesystem(const AStringView name){
    ScratchArena scratch(AssetsVolumeArenaScope::s_CookArena);
    Vector<__hidden_gather_filesystem::Entry, ScratchArena> entries(scratch);
    __hidden_gather_filesystem::Registry().copyTo(entries);
    if(entries.empty()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetGatherer: no output filesystem is registered"));
        return MakeUnexpected(Failure{});
    }
    if(name.empty() && entries.size() == 1u)
        return entries.front().publisher;

    AssetFilesystemPublisher selected = nullptr;
    for(const auto& entry : entries){
        if(entry.name.view() != name)
            continue;
        if(selected){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetGatherer: ambiguous filesystem '{}'"), ConvertString(name));
            return MakeUnexpected(Failure{});
        }
        selected = entry.publisher;
    }
    if(!selected){
        Vector<AStringView, ScratchArena> names(scratch);
        names.reserve(entries.size());
        for(const auto& entry : entries)
            names.push_back(entry.name.view());
        SortUniqueSequence<AStringView>(names);
        AString<ScratchArena> registered(scratch);
        for(const AStringView value : names){
            if(!registered.empty())
                registered += ", ";
            registered += value;
        }
        if(name.empty())
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetGatherer: multiple filesystems registered. Choose --filesystem from {}"), ConvertString(AStringView(registered)));
        else
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetGatherer: unknown filesystem '{}'. Registered filesystems: {}"), ConvertString(name), ConvertString(AStringView(registered)));
        return MakeUnexpected(Failure{});
    }
    return selected;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

