// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "operations.h"

#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ExclusiveBinaryStream final : NoCopy{
public:
    [[nodiscard]] b8 create(const Path<::ArenaBase>& path){
        m_stream.open(path, s_FileOpenBinary | OutputFileStream::noreplace);
        return m_stream.is_open();
    }

    [[nodiscard]] b8 write(const Span<const u8> bytes){
        if(!m_stream.is_open() || !CanRepresentStreamSize(bytes.size()))
            return false;
        if(!bytes.empty())
            m_stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<StreamSize>(bytes.size()));
        return m_stream.good();
    }

    [[nodiscard]] b8 close(){
        if(m_stream.is_open())
            m_stream.close();
        return m_stream.good();
    }


private:
    OutputFileStream m_stream;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

