// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>
#include <global/containers.h>
#include <global/inplace_function.h>
#include <CLI.hpp>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Utilities{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ConsoleArguments{
    i32 count;
    char** values;

    [[nodiscard]] AStringView text(const i32 index)const noexcept{
        if(index < 0 || index >= count || !values[index])
            return {};
        return values[index];
    }
};

[[nodiscard]] i32 RunGuardedApplication(const InplaceFunction<64u, i32()>& run, const InplaceFunction<64u, void(AStringView)>& report, i32 failure);

void ConsoleWrite(AStringView text);
void ConsoleWriteError(AStringView text);
b8 ConsoleReadLine(AString<::ArenaBase>& line);

class ToolCliOption{
public:
    explicit ToolCliOption(CLI::Option& option)noexcept : m_option(option){}
    void required(){ m_option.required(); }
    void captureDefault(){ m_option.capture_default_str(); }
    void expected(i32 count){ m_option.expected(count); }
    void expectedRange(i32 minimum, i32 maximum){ m_option.expected(minimum, maximum); }
    [[nodiscard]] usize count()const{ return m_option.count(); }


private:
    CLI::Option& m_option;
};

class ToolCliParseResult{
public:
    [[nodiscard]] b8 ok()const noexcept{ return m_ok; }
    [[nodiscard]] b8 helpRequested()const noexcept{ return m_help; }
    [[nodiscard]] AStringView message()const noexcept{ return m_message; }
    [[nodiscard]] i32 exitToConsole()const;
    [[nodiscard]] i32 exitLogged()const;


private:
    friend class ToolCli;
    b8 m_ok = true;
    b8 m_help = false;
    i32 m_exit = 0;
    AInteropString m_message;
    AInteropString m_stdout;
    AInteropString m_stderr;
};

class ToolCli final : NoCopy{
public:
    explicit ToolCli(AStringView description) : m_app(AInteropString(description)){}
    void setHelpFlag(AStringView names, AStringView description){ m_app.set_help_flag(AInteropString(names), AInteropString(description)); }
    ToolCliOption addText(AStringView names, AStringView description, AString<::ArenaBase>& output);
    ToolCliOption addTexts(AStringView names, AStringView description, Vector<AString<::ArenaBase>, ::ArenaBase>& output);
    ToolCliOption addFlag(AStringView names, AStringView description, b8& output);
    ToolCliOption addF64(AStringView names, AStringView description, f64& output);
    ToolCliOption addU16(AStringView names, AStringView description, u16& output);
    ToolCliOption addSize(AStringView names, AStringView description, usize& output);
    ToolCliOption addU32(AStringView names, AStringView description, u32& output);
    [[nodiscard]] ToolCliParseResult parse(const ConsoleArguments& arguments);
    [[nodiscard]] i32 validationExit(AStringView name, AStringView message)const;
    [[nodiscard]] usize count(AStringView name)const{ return m_app.count(AInteropString(name)); }
    void printHelp(b8 toError)const;


private:
    ToolCliParseResult resultFor(const CLI::ParseError& error)const;
    CLI::App m_app;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

