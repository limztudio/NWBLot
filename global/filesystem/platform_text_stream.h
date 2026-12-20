// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "operations.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class PlatformTextStream final : NoCopy{
public:
    [[nodiscard]] b8 createExclusive(const Path<::ArenaBase>& path){
        m_stream.clear();
        m_stream.open(path, s_FileOpenWrite | BasicOutputFileStream<tchar>::noreplace);
        return m_stream.is_open();
    }

    [[nodiscard]] b8 writeLine(const TStringView line){
        if(!m_stream.is_open())
            return false;
        m_stream << line << static_cast<tchar>('\n');
        m_stream.flush();
        return m_stream.good();
    }

    [[nodiscard]] b8 close(){
        if(!m_stream.is_open())
            return true;
        m_stream.close();
        return m_stream.good();
    }


private:
    BasicOutputFileStream<tchar> m_stream;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void WritePlatformConsoleLine(const TStringView line, const b8 errorStream){
    auto& stream = errorStream ? FOUNDATION_TCERR : FOUNDATION_TCOUT;
    stream << line << static_cast<tchar>('\n');
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void FlushPlatformConsole(const b8 errorStream){
    auto& stream = errorStream ? FOUNDATION_TCERR : FOUNDATION_TCOUT;
    stream.flush();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

