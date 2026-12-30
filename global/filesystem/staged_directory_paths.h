// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "path.h"

#include "../basic_string.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
struct StagedDirectoryPaths{
    using uses_leading_arena_t = ArenaT;


private:
    static constexpr char s_StagedDirectoryPrefix = '.';
    static constexpr AStringView s_StageDirectorySuffix = "_stage";
    static constexpr AStringView s_BackupDirectorySuffix = "_backup";
    static constexpr usize s_StageDirectorySuffixLength = s_StageDirectorySuffix.size();
    static constexpr usize s_BackupDirectorySuffixLength = s_BackupDirectorySuffix.size();
    static constexpr usize s_StageDirectoryNameExtraCharacters = 1u + s_StageDirectorySuffixLength;
    static constexpr usize s_BackupDirectoryNameExtraCharacters = 1u + s_BackupDirectorySuffixLength;


public:
    Path<ArenaT> stageDirectory;
    Path<ArenaT> backupDirectory;

    template<ArenaLike TempArenaT, typename SourceArenaT = ArenaT>
    [[nodiscard]] static StagedDirectoryPaths Create(TempArenaT& tempArena, const Path<SourceArenaT>& outputDirectory, const AStringView stageToken){
        ArenaT& pathArena = outputDirectory.arena();
        const Path<ArenaT> outputParentDirectory(pathArena, outputDirectory.parentPathView());
        const Path<ArenaT> stageBaseDirectory = outputParentDirectory.empty() ? Path<ArenaT>(pathArena, outputDirectory) : outputParentDirectory;

        StagedDirectoryPaths<ArenaT> output(pathArena);

        AString<TempArenaT> stageDirectoryName{tempArena};
        stageDirectoryName.reserve(stageToken.size() + s_StageDirectoryNameExtraCharacters);
        stageDirectoryName += s_StagedDirectoryPrefix;
        stageDirectoryName += stageToken;
        stageDirectoryName += s_StageDirectorySuffix;
        output.stageDirectory = stageBaseDirectory / stageDirectoryName;

        AString<TempArenaT> backupDirectoryName{tempArena};
        backupDirectoryName.reserve(stageToken.size() + s_BackupDirectoryNameExtraCharacters);
        backupDirectoryName += s_StagedDirectoryPrefix;
        backupDirectoryName += stageToken;
        backupDirectoryName += s_BackupDirectorySuffix;
        output.backupDirectory = stageBaseDirectory / backupDirectoryName;
        return output;
    }


public:
    explicit StagedDirectoryPaths(ArenaT& arena)noexcept(noexcept(decltype(stageDirectory)(arena)) && noexcept(decltype(backupDirectory)(arena)))
        : stageDirectory(arena)
        , backupDirectory(arena)
    {}
    StagedDirectoryPaths(const StagedDirectoryPaths&) = default;
    StagedDirectoryPaths(StagedDirectoryPaths&&)noexcept = default;
    explicit StagedDirectoryPaths(ArenaT& arena, const StagedDirectoryPaths& other)
        : stageDirectory(arena, other.stageDirectory)
        , backupDirectory(arena, other.backupDirectory)
    {}
    explicit StagedDirectoryPaths(ArenaT& arena, StagedDirectoryPaths&& other)
        : stageDirectory(arena, Move(other.stageDirectory))
        , backupDirectory(arena, Move(other.backupDirectory))
    {}

    StagedDirectoryPaths& operator=(const StagedDirectoryPaths&) = default;
    StagedDirectoryPaths& operator=(StagedDirectoryPaths&&) = default;

    template<typename OtherArenaT>
    explicit StagedDirectoryPaths(ArenaT& arena, const StagedDirectoryPaths<OtherArenaT>& other)
        : stageDirectory(arena, other.stageDirectory)
        , backupDirectory(arena, other.backupDirectory)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

