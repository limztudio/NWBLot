// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "filesystem_registry.h"

#include <core/assets/arena_names.h>
#include <core/common/log.h>
#include <impl/fs_volume/volume_publisher.adhd.h>

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline::AssetGatherer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gather_filesystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct Entry{
    ACompactString name;
    Core::Assets::AssetFilesystemPublisher publisher;
};

static constexpr Name s_FilesystemQueueArena("pipeline/asset_gatherer/filesystems");
static const FilesystemRegistration s_Volume("volume", &Impl::FsVolume::PublishAssetVolume);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static auto& Registry(){
    return Core::Assets::QueryAssetAutoRegistrationQueue<Entry, s_FilesystemQueueArena>();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FilesystemRegistration::FilesystemRegistration(const AStringView name, const Core::Assets::AssetFilesystemPublisher publisher){
    __hidden_gather_filesystem::Entry entry;
    if(!publisher || name.empty() || !entry.name.assign(name))
        return;
    entry.publisher = publisher;
    __hidden_gather_filesystem::Registry().appendUnique(entry, [](const auto& lhs, const auto& rhs){ return lhs.name == rhs.name && lhs.publisher == rhs.publisher; });
}

Expected<Core::Assets::AssetFilesystemPublisher> ResolveGatherFilesystem(const AStringView name, AssetCookWorkspace& workspace){
    Vector<__hidden_gather_filesystem::Entry, Core::Alloc::ScratchArena> entries(workspace.scratch);
    __hidden_gather_filesystem::Registry().copyTo(entries);
    Core::Assets::AssetFilesystemPublisher selected = nullptr;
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
        Vector<AStringView, Core::Alloc::ScratchArena> names(workspace.scratch);
        names.reserve(entries.size());
        for(const auto& entry : entries)
            names.push_back(entry.name.view());
        SortUniqueSequence<AStringView>(names);
        AString<Core::Alloc::ScratchArena> registered(workspace.scratch);
        for(const AStringView value : names){
            if(!registered.empty())
                registered += ", ";
            registered += value;
        }
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetGatherer: unknown filesystem '{}'. Registered filesystems: {}"), ConvertString(name), ConvertString(AStringView(registered)));
        return MakeUnexpected(Failure{});
    }
    return selected;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

