// OpenVChat SDL3 Client — the few socket calls that differ between systems.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#ifndef __EMSCRIPTEN__

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#endif

#include <cstddef>
#include <string>

namespace openvchat::net {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNone = INVALID_SOCKET;
#else
using Socket = int;
constexpr Socket kNone = -1;
#endif

// Starts Winsock, and keeps a peer that hangs up from ending the program (SIGPIPE).
void init();
void close(Socket s);
// Closes a non-blocking socket, after giving the other side a moment to read what was sent.
void finish(Socket s, int max_ms);
bool make_nonblocking(Socket s);

// Did the last call only fail because it would have had to wait?
bool would_block();

// Waits until the socket can be read or written, or the time is up.
struct Ready { bool read = false; bool write = false; };
Ready wait(Socket s, bool want_read, bool want_write, int timeout_ms);

// How many bytes went; 0 if none could go yet, -1 if the connection is gone.
int send_some(Socket s, const void* data, size_t len);
// How many bytes came; 0 if none are there yet, -1 if the connection is gone.
int receive_some(Socket s, void* data, size_t len);

} // namespace openvchat::net

#endif // !__EMSCRIPTEN__
