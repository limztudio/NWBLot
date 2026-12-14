// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <core/metascript/global.h>

#include <global/filesystem/path.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AdhdOutputKind{
    enum Enum : u8{
        GeneratedFile = 0u,
        CppExterns,
        SlangExterns,
        ShaderList,
        Depfile,
    };
};

struct AdhdStagedOutput{
    Path<Core::Metascript::MetaArena> path;
    Core::Metascript::MStringView content;
    Core::Metascript::MStringView sourceLabel;
    AdhdOutputKind::Enum kind = AdhdOutputKind::GeneratedFile;


public:
    explicit AdhdStagedOutput(
        Path<Core::Metascript::MetaArena> inPath,
        const Core::Metascript::MStringView inContent,
        const Core::Metascript::MStringView inSourceLabel,
        const AdhdOutputKind::Enum inKind = AdhdOutputKind::GeneratedFile
    )noexcept
        : path(Move(inPath))
        , content(inContent)
        , sourceLabel(inSourceLabel)
        , kind(inKind)
    {}
};

class AdhdOutputTransaction final : NoCopy{
public:
    AdhdOutputTransaction(Core::Metascript::MetaArena& arena, Span<const AdhdStagedOutput> outputs);


public:
    [[nodiscard]] b8 publish();


private:
    [[nodiscard]] b8 isDepfileOutput(usize outputIndex)const noexcept;
    void logOutputWriteFailure(usize outputIndex, const tchar* operation, const ErrorCode& error)const;
    void rollbackOutputs()noexcept;


private:
    Span<const AdhdStagedOutput> m_outputs;
    Core::Metascript::MVector<b8> m_hadExisting;
    Core::Metascript::MVector<b8> m_unchanged;
    Core::Metascript::MVector<b8> m_hasStaged;
    Core::Metascript::MVector<b8> m_hasBackup;
    Core::Metascript::MVector<b8> m_promoted;
    Core::Metascript::MVector<Path<Core::Metascript::MetaArena>> m_stagedPaths;
    Core::Metascript::MVector<Path<Core::Metascript::MetaArena>> m_backupPaths;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_COMPILER_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

