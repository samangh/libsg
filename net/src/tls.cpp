#include "sg/net/tls.h"
#include "sg/net/asio.h"

#include "sg/debug.h"
#include "error_translation.h"

#include <boost/asio/ssl/context.hpp>

#ifdef _WIN32
    #include <openssl/ssl.h> // for SSL_CTX_load_verify_store()
#endif

#include <stdexcept>

namespace {

/* Everything below TLS 1.2 is broken in ways not worth being compatible with, and asio's `tls`
 * methods still allow them. */
boost::asio::ssl::context::options baseline_options() {
    return boost::asio::ssl::context::default_workarounds | //
           boost::asio::ssl::context::no_sslv2 |            //
           boost::asio::ssl::context::no_sslv3 |            //
           boost::asio::ssl::context::no_tlsv1 |            //
           boost::asio::ssl::context::no_tlsv1_1 |          //
           boost::asio::ssl::context::single_dh_use;
}

/* Points the client's verifier at the operating system's trust store.
 *
 * On POSIX that is set_default_verify_paths() -- OpenSSL's configured CA bundle / directory. On
 * Windows OpenSSL ships no default bundle and does not read the Windows certificate store, so that
 * call loads nothing and every public certificate fails to verify. Since OpenSSL 3.2 the built-in
 * "winstore" provider exposes the Windows store as a CA-store URI; load that instead. */
void load_system_trust_store(boost::asio::ssl::context& context) {
#ifdef _WIN32
    if (::SSL_CTX_load_verify_store(context.native_handle(), "org.openssl.winstore://") != 1)
        SG_THROW(std::runtime_error, "sg::net: could not load the Windows certificate store");
#else
    boost::system::error_code ec;
    context.set_default_verify_paths(ec);
    if (ec)
        sg::net::detail::throw_net_error(ec);
#endif
}

} // namespace

namespace sg::net {

struct tls_context::impl {
    explicit impl(tls_role role)
    : context(role == tls_role::server ? boost::asio::ssl::context::tls_server
                                       : boost::asio::ssl::context::tls_client) {
        boost::system::error_code ec;
        context.set_options(baseline_options(), ec);
        if (ec)
            detail::throw_net_error(ec);
    }

    boost::asio::ssl::context context;
};

struct tls_context_access {
    static boost::asio::ssl::context& get(tls_context& context) { return context.m_impl->context; }
};

tls_context::tls_context(tls_role role) : m_impl(role) {}
tls_context::~tls_context() = default;

void tls_context::use_certificate_chain_file(const std::string& path) {
    boost::system::error_code ec;
    m_impl->context.use_certificate_chain_file(path, ec);
    if (ec)
        detail::throw_net_error(ec);
}

void tls_context::use_private_key_file(const std::string& path) {
    boost::system::error_code ec;
    m_impl->context.use_private_key_file(path, boost::asio::ssl::context::pem, ec);
    if (ec)
        detail::throw_net_error(ec);
}

void tls_context::load_verify_file(const std::string& path) {
    boost::system::error_code ec;
    m_impl->context.load_verify_file(path, ec);
    if (ec)
        detail::throw_net_error(ec);
}

ssl_ctx_st* tls_context::native_handle() { return m_impl->context.native_handle(); }

boost::asio::ssl::context& asio_ssl_context(tls_context& context) {
    return tls_context_access::get(context);
}

tls_config tls_server_config(const std::string& cert_chain_file,
                             const std::string& private_key_file) {
    auto context = std::make_shared<tls_context>(tls_role::server);
    context->use_certificate_chain_file(cert_chain_file);
    context->use_private_key_file(private_key_file);

    return {.context = std::move(context), .role = tls_role::server};
}

tls_config tls_client_config(std::string hostname) {
    auto context = std::make_shared<tls_context>(tls_role::client);
    auto& asio_context = asio_ssl_context(*context);
    load_system_trust_store(asio_context);

    /* Without this the handshake would succeed against any certificate at all. The name is checked
     * separately, per connection, by tls_transport. */
    boost::system::error_code ec;
    asio_context.set_verify_mode(boost::asio::ssl::verify_peer, ec);
    if (ec)
        detail::throw_net_error(ec);

    return {.context = std::move(context),
            .role = tls_role::client,
            .hostname = std::move(hostname)};
}

} // namespace sg::net
