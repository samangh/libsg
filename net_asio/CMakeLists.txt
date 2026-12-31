##
## sg::net::asio: the opt-in Boost.Asio interop, sg/net/asio/. It compiles nothing (what those
## headers declare is in sg::net); it puts them on the include path, and brings Boost and OpenSSL,
## both of which sg::net keeps private.
##

setup_interface(
  TARGET
    sg_net_asio
  NAMESPACE
    ${NAMESPACE}
  NAMESPACE_TARGET
    net::asio
  DIRECTORY
    ${CMAKE_CURRENT_SOURCE_DIR}

  LINK_INTERFACE
    sg::net
    Boost::boost
    $<$<BOOL:${LIBSG_TLS}>:OpenSSL::SSL OpenSSL::Crypto>
)
