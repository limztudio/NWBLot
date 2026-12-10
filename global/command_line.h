// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "basic_string.h"
#include "text_utils.h"
#include "type.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CharT>
[[nodiscard]] inline b8 CommandLineHasValidArgv(const isize argc, CharT** argv)noexcept{
    return argc > 0 && argv != nullptr && argv[0] != nullptr;
}

template<typename CLI, typename CharT>
inline void CommandLineParseApp(CLI& cli, const isize argc, CharT** argv)noexcept(noexcept(cli.parse(static_cast<int>(argc), argv)) && noexcept(CharT('\0')) && IsNothrowDestructible_V<CharT> && noexcept(cli.parse(1, DeclVal<CharT*(&)[2]>()))){
    if(CommandLineHasValidArgv(argc, argv)){
        cli.parse(static_cast<int>(argc), argv);
        return;
    }

    CharT emptyProgramName[] = { CharT('\0') };
    CharT* emptyArgv[] = { emptyProgramName, nullptr };
    cli.parse(1, emptyArgv);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

