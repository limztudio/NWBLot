// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "asset_file_publisher.h"

#include <core/common/log.h>

#include <global/binary.h>
#include <global/diagnostics.h>
#include <global/filesystem/exclusive_publication.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/staged_file_writer.h>
#include <global/scope_exit.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_asset_file_publisher{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using ScratchBytes = Vector<u8, ScratchArena>;
using ScratchPath = ::Path<ScratchArena>;

inline constexpr u32 s_MaxWindowsSharingRetries = 16u;
inline constexpr StringView s_WarningEventName = "warning";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsTransientWindowsRenameError(const ErrorCode& error)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return error.category() == SystemCategory() && (error.value() == ERROR_SHARING_VIOLATION || error.value() == ERROR_LOCK_VIOLATION);
#else
    (void)error;
    return false;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AssetFilePublisher::Write(const __hidden_asset_file_publisher::ScratchPath& path, const Span<const u8> bytes, const b8 replaceDifferent, __hidden_asset_file_publisher::ScratchBytes& existing){
    if(!replaceDifferent){
        const auto published = PublishUniqueFileIfAbsentOrIdentical(path, bytes);
        if(!published){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: cannot publish built asset without replacing existing data '{}'"), PathToString<tchar>(path));
            return false;
        }
        return true;
    }

    const auto read = ReadBinaryFile(path, existing);
    if(read && BytesMatch(existing, bytes))
        return true;
    if(!read && !IsMissingPathError(read.error())){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to publish built asset '{}'"), PathToString<tchar>(path));
        return false;
    }

    auto stagedResult = StagedFileWriter(path).stageUnique(bytes.data(), bytes.size());
    if(!stagedResult){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to publish built asset '{}'"), PathToString<tchar>(path));
        return false;
    }
    __hidden_asset_file_publisher::ScratchPath temporary = Move(*stagedResult);
    b8 ownsTemporary = true;
    ScopeExit removeTemporary([&temporary, &ownsTemporary]()noexcept{
        if(ownsTemporary && !RemoveFile(temporary)){
            CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = __hidden_asset_file_publisher::s_WarningEventName, .category = "built_asset_temporary_cleanup", .message = "AssetVolume: failed to remove temporary output", });
        }
    });

    Expected<void, ErrorCode> renameResult = RenamePath(temporary, path);
    for(u32 attempt = 1u; !renameResult && attempt < __hidden_asset_file_publisher::s_MaxWindowsSharingRetries; ++attempt){
        if(!__hidden_asset_file_publisher::IsTransientWindowsRenameError(renameResult.error()))
            break;
        SleepMS(1u);
        renameResult = RenamePath(temporary, path);
    }
    if(renameResult){
        ownsTemporary = false;
        return true;
    }
    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to publish built asset '{}'"), PathToString<tchar>(path));
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

