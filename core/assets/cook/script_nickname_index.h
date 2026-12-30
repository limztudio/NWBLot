// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "cook_metadata.h"

#include <global/expected.h>
#include <global/filesystem/operations_file_io.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsValidScriptNickname(AStringView nickname)noexcept;
[[nodiscard]] b8 IsReservedScriptNicknameName(Name nickname)noexcept;

[[nodiscard]] Expected<Path> ResolveAttributedScriptPath(
    Span<const Path> roots,
    AStringView attributeName,
    AStringView nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
);

[[nodiscard]] Expected<Path> ResolveAttributedScriptPathByName(
    Span<const Path> roots,
    AStringView attributeName,
    Name nickname,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
);

[[nodiscard]] Expected<Vector<Path, AssetArena>> CollectAttributedScriptPaths(
    Span<const Path> roots,
    AStringView attributeName,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
);

[[nodiscard]] b8 HasAttributedScriptNickname(
    Span<const Path> roots,
    AStringView attributeName,
    AStringView nickname
);

[[nodiscard]] b8 HasAttributedScriptNicknameByName(
    Span<const Path> roots,
    AStringView attributeName,
    Name nickname
);

[[nodiscard]] b8 ContainsAnyLogicNicknameToken(
    Span<const Path> logicRoots,
    AStringView rawText
);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

