#pragma once
#include <sg/export/common.h>
#include <sg/debug.h>

#include <stdexcept>
#include <string>
#include <cstdint>
#include <system_error>

#if defined(_WIN32)
    /* I could move this into the implementation file, and wrap GetLastError/WSAGetLastError() in
     * there, but there is no point. An application making use of these macros will have almost
     * certainly already included Windows.h */

    #pragma push_macro("WIN32_LEAN_AND_MEAN")
    #define WIN32_LEAN_AND_MEAN
    #include <Windows.h>  //for GetLastError() / DWORD
    #include <Winsock2.h> //for WSAGetLastError()
    #pragma pop_macro("WIN32_LEAN_AND_MEAN")
#endif

/* Throw std::system_error (a std::runtime_error) carrying the OS error, if fn failed.
 *
 * The error is copied before SG_THROW, whose trace may change it. */
#define SG_THROW_OS_ERROR_(failed, last_error)                                                     \
    do {                                                                                           \
        if (failed) {                                                                              \
            const auto sg_os_error_ = static_cast<int>(last_error);                                \
            SG_THROW(std::system_error, std::error_code(sg_os_error_, std::system_category()));    \
        }                                                                                          \
    } while (0)

#if defined(_WIN32)
    /* On Windows, most functions return 0 on error */
    #define THROW_ON_ERRORNO(fn) SG_THROW_OS_ERROR_((fn) == 0, GetLastError())
    #define THROW_ON_ERRORNO_SOCKET(fn) SG_THROW_OS_ERROR_((fn) == SOCKET_ERROR, WSAGetLastError())
#else
    #include <cerrno>

    #define THROW_ON_ERRORNO(fn) SG_THROW_OS_ERROR_((fn) != 0, errno)
    #define THROW_ON_ERRORNO_SOCKET(fn) THROW_ON_ERRORNO(fn)
#endif

namespace sg::error {

#if defined(_WIN32)
std::string SG_COMMON_EXPORT windows_error_message(DWORD errorID);
#endif

} // namespace sg::windows

