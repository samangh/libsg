##
## sg::net::asio: the opt-in Boost.Asio interop, sg/net/asio.h. It compiles nothing (what the header
## declares is in sg::net); it puts the header on the include path, and brings Boost, which sg::net
## keeps private.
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
)
