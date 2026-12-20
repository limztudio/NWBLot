// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/core.h>

#include <global/binary.h>
#include <global/diagnostics.h>
#include <global/inplace_function.h>
#include <global/scope_exit.h>
#include <global/simplemath.h>

#include <microhttpd.h>
#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::MicroHttpd{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename State>
class HttpRequest final : NoCopy{
public:
    HttpRequest(MHD_Connection& connection, const AStringView method, const AStringView path, const char* bytes, usize& count, void*& context)noexcept
        : m_connection(connection), m_method(method), m_path(path), m_bytes(bytes), m_count(count), m_context(context)
    {}

    [[nodiscard]] AStringView method()const noexcept{ return m_method; }
    [[nodiscard]] AStringView path()const noexcept{ return m_path; }
    [[nodiscard]] AStringView header(const AStringView name)const{
        const char* text = MHD_lookup_connection_value(&m_connection, MHD_HEADER_KIND, AInteropString(name).c_str());
        return text ? AStringView(text) : AStringView{};
    }
    [[nodiscard]] BinaryByteView body()const noexcept{ return { reinterpret_cast<const u8*>(m_bytes), m_count }; }
    void consume()noexcept{ m_count = 0u; }

    [[nodiscard]] b8 started()const noexcept{ return m_context != nullptr; }

    [[nodiscard]] b8 begin(){
        if(started())
            return false;
        void* const storage = Core::Alloc::CoreAllocAligned(sizeof(State), alignof(State));
        if(!storage)
            return false;
        ScopeExit release([&]()noexcept{ Core::Alloc::CoreFreeAligned(storage); });
        m_context = ::new(storage) State();
        release.release();
        return true;
    }

    [[nodiscard]] State& state()const noexcept{ return *MakeNotNull(static_cast<State*>(m_context)); }

    [[nodiscard]] b8 respond(const u32 status, const AStringView text)noexcept{
        static char s_EmptyBody[] = "";
        auto* response = MHD_create_response_from_buffer(text.size(), text.empty() ? s_EmptyBody : const_cast<char*>(text.data()), MHD_RESPMEM_MUST_COPY);
        if(!response)
            return false;
        const auto result = MHD_queue_response(&m_connection, status, response);
        MHD_destroy_response(response);
        return result == MHD_YES;
    }


private:
    MHD_Connection& m_connection;
    AStringView m_method;
    AStringView m_path;
    const char* m_bytes;
    usize& m_count;
    void*& m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename State>
class LoopbackHttp final : NoCopy{
public:
    using Handler = InplaceFunction<64u, b8(HttpRequest<State>&)>;

    ~LoopbackHttp()noexcept{ stop(); }

    [[nodiscard]] b8 start(const u16 port, const Handler& handler){
        if(m_daemon || !handler)
            return false;
        m_handler = handler;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        m_daemon = MHD_start_daemon(
            MHD_USE_INTERNAL_POLLING_THREAD, 0u, nullptr, nullptr, &Dispatch, this,
            MHD_OPTION_SOCK_ADDR_LEN, static_cast<socklen_t>(sizeof(address)), &address,
            MHD_OPTION_NOTIFY_COMPLETED, &Complete, nullptr, MHD_OPTION_END
        );
        if(!m_daemon)
            return false;
        m_port = port;
        if(const auto* info = MHD_get_daemon_info(m_daemon, MHD_DAEMON_INFO_BIND_PORT); info && info->port != 0u)
            m_port = info->port;
        if(!m_port){
            if(const auto* info = MHD_get_daemon_info(m_daemon, MHD_DAEMON_INFO_LISTEN_FD)){
                socklen_t length = static_cast<socklen_t>(sizeof(address));
                if(getsockname(info->listen_fd, reinterpret_cast<sockaddr*>(&address), &length) == 0)
                    m_port = ntohs(address.sin_port);
            }
        }
        if(m_port)
            return true;
        stop();
        return false;
    }

    void stop()noexcept{
        if(m_daemon)
            MHD_stop_daemon(m_daemon);
        m_daemon = nullptr;
        m_port = 0u;
        m_handler.reset();
    }

    [[nodiscard]] u16 boundPort()const noexcept{ return m_port; }


private:
    static MHD_Result Dispatch(void* server, MHD_Connection* connection, const char* path, const char* method, const char*, const char* data, size_t* size, void** context)noexcept{
        if(!server || !connection || !path || !method || !size || !context)
            return MHD_NO;
        HttpRequest<State> request(*connection, method, path, data, *size, *context);
        try{
            return static_cast<LoopbackHttp*>(server)->m_handler(request) ? MHD_YES : MHD_NO;
        }
        catch(...){
            CaptureDiagnosticEvent("http_request", "HTTP request handler failed", __FILE__, __LINE__);
            return MHD_NO;
        }
    }

    static void Complete(void*, MHD_Connection*, void** context, MHD_RequestTerminationCode)noexcept{
        if(!context || !*context)
            return;
        auto* state = static_cast<State*>(*context);
        *context = nullptr;
        try{
            state->~State();
        }
        catch(...){
            CaptureDiagnosticEvent("http_request", "HTTP request state cleanup failed", __FILE__, __LINE__);
        }
        Core::Alloc::CoreFreeAligned(state);
    }


private:
    Handler m_handler;
    MHD_Daemon* m_daemon = nullptr;
    u16 m_port = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 SendLoopbackText(const u16 port, const AStringView text)noexcept{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const SOCKET fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(fd == INVALID_SOCKET)
        return false;
    ScopeExit cleanup([&]()noexcept{ ::closesocket(fd); });
    if(::connect(fd, reinterpret_cast<const sockaddr*>(&address), static_cast<int>(sizeof(address))) != 0)
        return false;
#else
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if(fd < 0)
        return false;
    ScopeExit cleanup([&]()noexcept{ ::close(fd); });
    while(::connect(fd, reinterpret_cast<const sockaddr*>(&address), static_cast<socklen_t>(sizeof(address))) != 0){
        if(errno != EINTR)
            return false;
    }
#endif
    usize offset = 0u;
    while(offset < text.size()){
        const usize remaining = text.size() - offset;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        const int sent = ::send(fd, text.data() + offset, static_cast<int>(Min<usize>(remaining, Limit<int>::s_Max)), 0);
#else
        const isize sent = ::send(fd, text.data() + offset, remaining, MSG_NOSIGNAL);
        if(sent < 0 && errno == EINTR)
            continue;
#endif
        if(sent <= 0)
            return false;
        offset += static_cast<usize>(sent);
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

