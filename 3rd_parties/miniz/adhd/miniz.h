// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/generic.h>
#include <global/span.h>
#include <global/type_properties.h>

#include <miniz.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Bindings::Miniz{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class InflatedBuffer final : NoCopy{
public:
    ~InflatedBuffer(){
        if(m_data)
            mz_free(m_data);
    }

    [[nodiscard]] b8 inflate(const Span<const u8> source){
        if(m_data)
            mz_free(m_data);
        m_data = tinfl_decompress_mem_to_heap(source.data(), source.size(), &m_size, TINFL_FLAG_PARSE_ZLIB_HEADER);
        return m_data != nullptr;
    }

    [[nodiscard]] Span<u8> bytes()noexcept{ return {static_cast<u8*>(m_data), m_size}; }

private:
    void* m_data = nullptr;
    usize m_size = 0u;
};

[[nodiscard]] inline b8 IsEmptyStream(const Span<const u8> source){
    u8 dummy = 0u;
    return tinfl_decompress_mem_to_mem(&dummy, 0u, source.data(), source.size(), TINFL_FLAG_PARSE_ZLIB_HEADER) == 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

