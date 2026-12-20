// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>
#include <global/global.h>
#include <global/sync.h>

#include <curl/curl.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Curl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline i32 Initialize()noexcept{
    static Futex s_InitLock;
    static b8 s_Initialized = false;
    const NothrowScopedLock lock(s_InitLock);
    if(s_Initialized)
        return CURLE_OK;
    const CURLcode status = curl_global_init(CURL_GLOBAL_ALL);
    s_Initialized = status == CURLE_OK;
    return static_cast<i32>(status);
}

[[nodiscard]] inline AStringView ErrorText(const i32 code)noexcept{
    return curl_easy_strerror(static_cast<CURLcode>(code));
}

inline constexpr usize s_MaxBodySize = static_cast<usize>(Limit<curl_off_t>::s_Max);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Easy final : NoCopy{
public:
    ~Easy()noexcept{
        if(m_handle)
            curl_easy_cleanup(m_handle);
    }

    [[nodiscard]] i32 open()noexcept{
        if(!m_handle)
            m_handle = curl_easy_init();
        return m_handle ? CURLE_OK : CURLE_FAILED_INIT;
    }

    [[nodiscard]] i32 setLong(const CURLoption option, const i32 value)noexcept{ return curl_easy_setopt(m_handle, option, static_cast<long>(value)); }
    [[nodiscard]] i32 setUrl(const AString<::ArenaBase>& url)noexcept{ return curl_easy_setopt(m_handle, CURLOPT_URL, url.c_str()); }
    [[nodiscard]] i32 setBody(const Span<const u8> bytes)noexcept{ return curl_easy_setopt(m_handle, CURLOPT_POSTFIELDS, reinterpret_cast<const char*>(bytes.data())); }
    [[nodiscard]] i32 setBodySize(const usize size)noexcept{ return curl_easy_setopt(m_handle, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(size)); }
    [[nodiscard]] i32 perform()noexcept{ return curl_easy_perform(m_handle); }

    [[nodiscard]] i32 readStatus(i32& status)const noexcept{
        long value = 0;
        const CURLcode result = curl_easy_getinfo(m_handle, CURLINFO_RESPONSE_CODE, &value);
        status = static_cast<i32>(value);
        return result;
    }


private:
    CURL* m_handle = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

