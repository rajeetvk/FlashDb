#pragma once

// Tiny portability layer so the same networking code builds on
// Windows (Winsock) and on Linux/macOS (BSD sockets).
// The rest of the code base only talks to the names defined here.

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

typedef SOCKET socket_t;
typedef WSAPOLLFD pollfd_t;

inline int net_poll(pollfd_t* fds, size_t count, int timeout_ms)
{
    return WSAPoll(fds, (ULONG)count, timeout_ms);
}
inline void net_close(socket_t s) { closesocket(s); }
inline int net_last_error() { return WSAGetLastError(); }

#else

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>

typedef int socket_t;
typedef struct pollfd pollfd_t;

#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
#define SOCKET_ERROR (-1)
#endif

inline int net_poll(pollfd_t* fds, size_t count, int timeout_ms)
{
    return poll(fds, (nfds_t)count, timeout_ms);
}
inline void net_close(socket_t s) { close(s); }
inline int net_last_error() { return errno; }

#endif

// WSAStartup / WSACleanup on Windows, ignore SIGPIPE on POSIX
// (writing to a socket the client already closed must not kill the server).
inline bool net_init()
{
#ifdef _WIN32
    WSADATA wsadata;
    return WSAStartup(MAKEWORD(2, 2), &wsadata) == 0;
#else
    signal(SIGPIPE, SIG_IGN);
    return true;
#endif
}

inline void net_cleanup()
{
#ifdef _WIN32
    WSACleanup();
#endif
}

// send() can write fewer bytes than asked for, so loop until everything is out.
inline bool net_send_all(socket_t s, const char* data, size_t len)
{
    size_t sent = 0;
    while (sent < len)
    {
        int n = send(s, data + sent, (int)(len - sent), 0);
        if (n <= 0)
        {
#ifndef _WIN32
            if (n < 0 && errno == EINTR) continue;
#endif
            return false;
        }
        sent += (size_t)n;
    }
    return true;
}
