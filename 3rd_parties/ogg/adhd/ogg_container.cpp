// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "ogg_container.h"

#include <global/scope_exit.h>
#include <global/simplemath.h>

#include <ogg/ogg.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Ogg{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 IsCompleteOggStream(const Span<const u8> bytes)noexcept{
    ogg_sync_state state{};
    if(ogg_sync_init(&state) != 0)
        return false;
    ScopeExit release([&state]()noexcept{ ogg_sync_clear(&state); });

    usize offset = 0u;
    usize consumed = 0u;
    i32 serial = 0;
    u32 number = 0u;
    b8 continued = false;
    while(offset < bytes.size()){
        const usize count = Min<usize>(65536u, bytes.size() - offset);
        char* const buffer = ogg_sync_buffer(&state, static_cast<long>(count));
        if(!buffer)
            return false;
        FOUNDATION_MEMCPY(buffer, count, bytes.data() + offset, count);
        if(ogg_sync_wrote(&state, static_cast<long>(count)) != 0)
            return false;
        offset += count;

        for(;;){
            ogg_page page{};
            const long size = ogg_sync_pageseek(&state, &page);
            if(size == 0)
                break;
            if(size < 0 || ogg_page_version(&page) != 0 || static_cast<u32>(ogg_page_pageno(&page)) != number)
                return false;
            if(number == 0u)
                serial = ogg_page_serialno(&page);
            if((ogg_page_bos(&page) != 0) != (number == 0u) || ogg_page_serialno(&page) != serial || (ogg_page_continued(&page) != 0) != continued)
                return false;
            consumed += static_cast<usize>(size);
            ++number;
            if(page.header_len > 27)
                continued = page.header[page.header_len - 1] == 255u;
            if(ogg_page_eos(&page))
                return !continued && consumed == bytes.size();
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

