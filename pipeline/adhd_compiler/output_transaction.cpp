// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "output_transaction.h"

#include <core/common/log.h>

#include <global/filesystem.h>
#include <global/filesystem/staged_file_writer.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_output_transaction{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_MaxRenameAttempts = 16u;
inline constexpr u32 s_MaxRenameDelayMs = 16u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsTransientRenameError(const ErrorCode& error)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return error.category() == SystemCategory() && (error.value() == ERROR_SHARING_VIOLATION || error.value() == ERROR_LOCK_VIOLATION || error.value() == ERROR_ACCESS_DENIED);
#else
    (void)error;
    return false;
#endif
}

template<typename FromArenaT, typename ToArenaT>
[[nodiscard]] Expected<void, ErrorCode> RenamePathWithRetry(const Path<FromArenaT>& from, const Path<ToArenaT>& to)noexcept{
    Expected<void, ErrorCode> result = RenamePath(from, to);
    u32 delayMs = 1u;
    for(u32 attempt = 1u; !result && attempt < s_MaxRenameAttempts; ++attempt){
        if(!IsTransientRenameError(result.error()))
            break;
        SleepMS(delayMs);
        if(delayMs < s_MaxRenameDelayMs)
            delayMs *= 2u;
        result = RenamePath(from, to);
    }
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AdhdOutputTransaction::AdhdOutputTransaction(Core::Metascript::MetaArena& arena, const Span<const AdhdStagedOutput> outputs)
    : m_outputs(outputs)
    , m_hadExisting(arena)
    , m_unchanged(arena)
    , m_hasStaged(arena)
    , m_hasBackup(arena)
    , m_promoted(arena)
    , m_stagedPaths(arena)
    , m_backupPaths(arena)
{
    const usize totalOutputs = m_outputs.size();
    m_hadExisting.resize(totalOutputs, false);
    m_unchanged.resize(totalOutputs, false);
    m_hasStaged.resize(totalOutputs, false);
    m_hasBackup.resize(totalOutputs, false);
    m_promoted.resize(totalOutputs, false);
    m_stagedPaths.reserve(totalOutputs);
    m_backupPaths.reserve(totalOutputs);
    for(usize k = 0u; k < totalOutputs; ++k){
        m_stagedPaths.emplace_back(arena);
        m_backupPaths.emplace_back(arena);
    }
}


b8 AdhdOutputTransaction::publish(){
    const usize totalOutputs = m_outputs.size();
    for(usize k = 0u; k < totalOutputs; ++k){
        const AdhdStagedOutput& entry = m_outputs[k];
        if(!CanRepresentStreamSize(static_cast<u64>(entry.content.size()))){
            logOutputWriteFailure(k, FOUNDATION_TEXT("measure output"), MakeErrorCode(ErrorCondition::value_too_large));
            return false;
        }
        const auto exists = FileExistsNoFollow(entry.path);
        if(!exists){
            logOutputWriteFailure(k, FOUNDATION_TEXT("inspect destination"), exists.error());
            return false;
        }
        if(*exists){
            const auto regular = IsRegularFile(entry.path);
            if(!regular || !*regular){
                logOutputWriteFailure(k, FOUNDATION_TEXT("check file type"), regular ? MakeErrorCode(ErrorCondition::invalid_argument) : regular.error());
                return false;
            }
            m_hadExisting[k] = true;
            if(!isDepfileOutput(k) && VerifyBinaryFileBytes(entry.path, entry.content.data(), entry.content.size()))
                m_unchanged[k] = true;
        }
    }

    for(usize k = 0u; k < totalOutputs; ++k){
        if(m_unchanged[k])
            continue;
        const AdhdStagedOutput& entry = m_outputs[k];
        const auto staged = StagedFileWriter(entry.path).stageUnique(entry.content.data(), entry.content.size());
        if(!staged){
            logOutputWriteFailure(k, FOUNDATION_TEXT("stage contents"), staged.error());
            rollbackOutputs();
            return false;
        }
        m_stagedPaths[k] = *staged;
        m_hasStaged[k] = true;
    }

    for(usize k = 0u; k < totalOutputs; ++k){
        if(!m_hadExisting[k] || m_unchanged[k])
            continue;
        const AdhdStagedOutput& entry = m_outputs[k];
        const auto stillExists = FileExistsNoFollow(entry.path);
        if(!stillExists){
            logOutputWriteFailure(k, FOUNDATION_TEXT("recheck destination"), stillExists.error());
            rollbackOutputs();
            return false;
        }
        if(!*stillExists){
            m_hadExisting[k] = false;
            continue;
        }
        const auto reservedBackup = StagedFileWriter(entry.path).stageUnique(nullptr, 0u, FOUNDATION_TEXT("backup"));
        if(!reservedBackup){
            logOutputWriteFailure(k, FOUNDATION_TEXT("reserve backup"), reservedBackup.error());
            rollbackOutputs();
            return false;
        }
        const auto backedUp = __hidden_output_transaction::RenamePathWithRetry(entry.path, *reservedBackup);
        if(!backedUp){
            const auto removedBackup = RemoveFile(*reservedBackup);
            if(!removedBackup)
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("AdhdCompiler: failed removing backup reservation '{}'"), PathToString<tchar>(*reservedBackup));
            logOutputWriteFailure(k, FOUNDATION_TEXT("back up destination"), backedUp.error());
            rollbackOutputs();
            return false;
        }
        m_backupPaths[k] = *reservedBackup;
        m_hasBackup[k] = true;
    }

    for(usize k = 0u; k < totalOutputs; ++k){
        if(m_unchanged[k])
            continue;
        const auto finalized = __hidden_output_transaction::RenamePathWithRetry(m_stagedPaths[k], m_outputs[k].path);
        if(!finalized){
            logOutputWriteFailure(k, FOUNDATION_TEXT("publish staged file"), finalized.error());
            rollbackOutputs();
            return false;
        }
        m_hasStaged[k] = false;
        m_promoted[k] = true;
    }

    for(usize k = 0u; k < totalOutputs; ++k){
        if(!m_hasBackup[k])
            continue;
        const auto removedBackup = RemoveFile(m_backupPaths[k]);
        if(!removedBackup)
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("AdhdCompiler: failed removing backup '{}'"), PathToString<tchar>(m_backupPaths[k]));
    }
    return true;
}


b8 AdhdOutputTransaction::isDepfileOutput(const usize outputIndex)const noexcept{
    return m_outputs[outputIndex].kind == AdhdOutputKind::Depfile;
}

void AdhdOutputTransaction::logOutputWriteFailure(const usize outputIndex, const tchar* const operation, const ErrorCode& error)const{
    const AdhdStagedOutput& entry = m_outputs[outputIndex];
    const tchar* kind = FOUNDATION_TEXT("generated output");
    switch(entry.kind){
    case AdhdOutputKind::Depfile: kind = FOUNDATION_TEXT("depfile"); break;
    case AdhdOutputKind::CppExterns: kind = FOUNDATION_TEXT("C++ externs"); break;
    case AdhdOutputKind::SlangExterns: kind = FOUNDATION_TEXT("Slang externs"); break;
    case AdhdOutputKind::ShaderList: kind = FOUNDATION_TEXT("shader list"); break;
    case AdhdOutputKind::GeneratedFile: break;
    }
    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AdhdCompiler: failed to write {} '{}' for '{}' (operation '{}', error {})"), kind, PathToString<tchar>(entry.path), ConvertString(entry.sourceLabel), operation, error.value());
}

void AdhdOutputTransaction::rollbackOutputs()noexcept{
    const usize totalOutputs = m_outputs.size();
    for(usize rev = totalOutputs; rev > 0u; --rev){
        const usize k = rev - 1u;
        const AdhdStagedOutput& entry = m_outputs[k];
        if(m_promoted[k]){
            const auto removed = RemoveFile(entry.path);
            if(!removed)
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("AdhdCompiler: rollback failed removing '{}'"), PathToString<tchar>(entry.path));
        }
        if(m_hasBackup[k]){
            const auto restored = __hidden_output_transaction::RenamePathWithRetry(m_backupPaths[k], entry.path);
            if(!restored)
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("AdhdCompiler: rollback failed restoring '{}'"), PathToString<tchar>(entry.path));
        }
        if(m_hasStaged[k]){
            const auto removed = RemoveFile(m_stagedPaths[k]);
            if(!removed)
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("AdhdCompiler: rollback failed removing staged '{}'"), PathToString<tchar>(m_stagedPaths[k]));
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

