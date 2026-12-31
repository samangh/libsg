#pragma once

#ifdef LIBSG_NET_TLS

#include <sg/export/net.h>

#include "tcp_transport.h"

#include <sg/pimpl.h>

#include <memory>
#include <string>

/* OpenSSL's SSL_CTX */
struct ssl_ctx_st;

namespace sg::net {

/** Which end of the TLS connection this is */
enum class tls_role { client, server };

/** @brief The certificates, keys and trust store behind TLS connections.
 *
 * One context can back any number of connections. It refuses anything older than TLS 1.2.
 *
 * Everything not covered here can be set up through @ref native_handle(), with OpenSSL, or through
 * @c asio_ssl_context() in sg/net/asio/asio.h, with Boost.Asio. */
class SG_NET_EXPORT tls_context {
  public:
    /** An empty context for @p role: no certificate, and nothing trusted yet. */
    explicit tls_context(tls_role role);
    ~tls_context();

    tls_context(const tls_context&) = delete;
    tls_context& operator=(const tls_context&) = delete;

    /** Loads the certificate chain to present to the peer, from a PEM file. */
    void use_certificate_chain_file(const std::string& path);

    /** Loads the private key of that certificate, from a PEM file. */
    void use_private_key_file(const std::string& path);

    /** Trusts the certificate authorities in a PEM file, on top of any trusted already. */
    void load_verify_file(const std::string& path);

    /** The OpenSSL context. */
    [[nodiscard]] ssl_ctx_st* native_handle();

  private:
    struct impl;
    sg::pimpl<impl> m_impl;
    friend struct tls_context_access;
};

/** @brief Settings for TLS TCP transport. Cheap to copy and can back multiple connections.
 *
 * Prefer @ref tls_server_config() / @ref tls_client_config() unless you need to set up the
 * context yourself.
 */
struct tls_config {
    /** Holds the certificates, keys and trust store. Must not be null. */
    std::shared_ptr<tls_context> context;

    tls_role role{tls_role::server};

    /** Hostname to be checked against the server's certificate. Leave this empty if the peer is not
     * being authenticated by name */
    std::string hostname{};

    unsigned handshake_timeout_msec{1000}; // 0 = no timeout

    /** timeout for a graceful shutdown.*/
    unsigned shutdown_timeout_msec{1000}; //0 = no timeout.
};

/** @brief Config for the listening end, from a PEM certificate chain and its private key.
 *
 * Client certificates are neither requested nor checked. For mutual TLS, add the trust store with
 * @c tls_context::load_verify_file() and set a verify mode through @c tls_context::native_handle()
 * or @c asio_ssl_context().
 */
SG_NET_EXPORT tls_config tls_server_config(const std::string& cert_chain_file,
                                           const std::string& private_key_file);

/** @brief Config for a client, authenticating the peer against the system trust store.
 *
 * Pass the name you expect to find on the certificate, which is not always the address you dialled.
 */
SG_NET_EXPORT tls_config tls_client_config(std::string hostname);

/** A @ref transport_factory that gives each connection TLS with @p config.
 *
 * Every byte handed to @c tcp_session::write() is then encrypted on the wire, and everything
 * reported through @c OnDataAvailable has been decrypted. */
SG_NET_EXPORT transport_factory tls_transport_factory(tls_config config);

} // namespace sg::net

#endif