##
## Source files
##

setup_library(
  TARGET
    sg_net
  NAMESPACE
    ${NAMESPACE}
  NAMESPACE_TARGET
     net
  DIRECTORY
    ${CMAKE_CURRENT_SOURCE_DIR}

  SOURCES_PRIVATE
    src/net.cpp
    src/error_translation.cpp
    $<$<BOOL:${LIBSG_TLS}>:
      src/tls.cpp
      src/tcp_transport_tls.cpp>
    $<IF:$<BOOL:${WIN32}>,
      src/interfaces_win32.cpp,
      src/interfaces_posix.cpp>
    src/tcp_transport_plain.cpp
    src/tcp_session.cpp
    src/tcp_server.cpp
    src/io_pool.cpp
    src/tcp_client.cpp
    src/tcp_client_sync.cpp
    src/tcp_native.cpp

  INCLUDE_INTERFACE
  INCLUDE_PUBLIC
  INCLUDE_PRIVATE
    # sg/net/asio/asio.h, which is sg::net::asio's (see net_asio/CMakeLists.txt)
    ${PROJECT_SOURCE_DIR}/net_asio/include
  LINK_INTERFACE
  LINK_PUBLIC
    sg::common
    $<$<OR:$<BOOL:${MSYS2}>,$<BOOL:${WIN32}>>:mswsock ws2_32>
  LINK_PRIVATE
    # No public sg::net header uses it; sg::net::asio passes it on to those that want Asio. (It
    # reaches sg::net's users all the same, through sg::common, for sg/uuid.h.)
    Boost::boost
    sg::boost_helpers
    # sg/net/tls.h forward-declares ssl_ctx_st rather than including OpenSSL
    $<$<BOOL:${LIBSG_TLS}>:OpenSSL::SSL OpenSSL::Crypto>
    $<$<BOOL:${WIN32}>:iphlpapi> # for GetAdaptersAddresses() in src/interfaces_win32.cpp
  COMPILE_OPTIONS_INTERFACE
  COMPILE_OPTIONS_PUBLIC
  COMPILE_OPTIONS_PRIVATE
  COMPILE_FEATURES_INTERFACE
  COMPILE_FEATURES_PUBLIC
    cxx_std_20
  COMPILE_FEATURES_PRIVATE
  COMPILE_DEFINITIONS_PUBLIC
    $<$<BOOL:${LIBSG_TLS}>:LIBSG_NET_TLS>
    # FMT_HEADER_ONLY

  ## Options
  GENERATE_EXPORT_HEADER
  VISIBILITY_HIDDEN
  # STATIC
)
