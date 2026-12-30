// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/array.h>
#include <global/generic.h>
#include <global/process.h>

#include <cerrno>
#include <fcntl.h>
#include <poll.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class PosixSignalEvent final : NoCopy{
private:
    static inline volatile SignalAtomic s_Write = -1;


private:
    static void Notify(int)noexcept{
        const int saved = errno;
        const int fd = s_Write;
        if(fd >= 0){
            const u8 byte = 1u;
            while(::write(fd, &byte, sizeof(byte)) < 0 && errno == EINTR){}
        }
        errno = saved;
    }


public:
    ~PosixSignalEvent()noexcept{
        if(m_read < 0)
            return;
        const int fd = s_Write;
        s_Write = -1;
        if(m_first > 0)
            sigaction(m_first, &m_previousFirst, nullptr);
        if(m_second > 0)
            sigaction(m_second, &m_previousSecond, nullptr);
        ::close(m_read);
        ::close(fd);
    }


public:
    [[nodiscard]] b8 listen(const ProcessSignal::Enum first, const ProcessSignal::Enum second)noexcept{
        if(m_read >= 0 || s_Write >= 0)
            return false;
        Array<int, 2u> descriptors{};
        if(::pipe2(descriptors.data(), O_CLOEXEC | O_NONBLOCK) != 0)
            return false;
        m_read = descriptors[0];
        s_Write = descriptors[1];
        struct sigaction action{};
        action.sa_handler = &Notify;
        action.sa_flags = SA_RESTART;
        sigemptyset(&action.sa_mask);
        if(sigaction(first, &action, &m_previousFirst) != 0)
            return false;
        m_first = first;
        if(sigaction(second, &action, &m_previousSecond) != 0)
            return false;
        m_second = second;
        return true;
    }

    [[nodiscard]] b8 wait()const noexcept{
        if(m_read < 0)
            return false;
        pollfd request{ m_read, POLLIN, 0 };
        while(poll(&request, 1, -1) < 0){
            if(errno != EINTR)
                return false;
        }
        return (request.revents & POLLIN) != 0;
    }


private:
    struct sigaction m_previousFirst{};
    struct sigaction m_previousSecond{};
    int m_read = -1;
    int m_first = 0;
    int m_second = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

