// OpenVChat SDL3 Client — TLS over a non-blocking socket, for one thread.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "tls_stream.hpp"

#ifndef __EMSCRIPTEN__

#ifdef OPENVCHAT_HAS_OPENSSL
#  ifdef _WIN32
#    include <wincrypt.h>       // before OpenSSL, which takes back the names both use
#  endif
#  include <openssl/err.h>
#  include <openssl/evp.h>
#  include <openssl/ssl.h>
#  include <openssl/x509.h>
#  include <openssl/x509_vfy.h>
#  include <openssl/x509v3.h>
#  if OPENSSL_VERSION_NUMBER < 0x30000000L
#    define SSL_get1_peer_certificate SSL_get_peer_certificate
#  endif
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>

namespace openvchat {

#ifdef OPENVCHAT_HAS_OPENSSL

struct TlsStream::Impl {
    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;
    bool write_wants_read = false;
    bool usable = false;

    ~Impl() {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
    }
};

namespace {

// The authorities this computer trusts. OpenSSL looks where it was built to look, which in a program
// carried from another computer may be nowhere, so the usual places are tried as well.
void trust_this_computers_authorities(SSL_CTX* ctx) {
    SSL_CTX_set_default_verify_paths(ctx);
#ifdef _WIN32
    X509_STORE* store = SSL_CTX_get_cert_store(ctx);
    if (HCERTSTORE roots = CertOpenSystemStoreW(0, L"ROOT")) {
        for (PCCERT_CONTEXT c = nullptr; (c = CertEnumCertificatesInStore(roots, c)) != nullptr;) {
            const unsigned char* der = c->pbCertEncoded;
            if (X509* x = d2i_X509(nullptr, &der, static_cast<long>(c->cbCertEncoded))) {
                X509_STORE_add_cert(store, x);
                X509_free(x);
            }
        }
        CertCloseStore(roots, 0);
    }
#else
    for (const char* bundle : {"/etc/ssl/certs/ca-certificates.crt",        // Debian, Ubuntu, Arch
                               "/etc/pki/tls/certs/ca-bundle.crt",          // Fedora, Red Hat
                               "/etc/ssl/ca-bundle.pem",                    // openSUSE
                               "/etc/ssl/cert.pem"}) {                      // macOS, Alpine
        if (std::ifstream(bundle).good() && SSL_CTX_load_verify_locations(ctx, bundle, nullptr) == 1) break;
    }
#endif
    ERR_clear_error();
}

std::string sha256_of(X509* cert) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (X509_digest(cert, EVP_sha256(), digest, &len) != 1) return {};
    std::string out;
    for (unsigned int i = 0; i < len; ++i) {
        char hex[3];
        std::snprintf(hex, sizeof(hex), "%02x", digest[i]);
        out += hex;
    }
    return out;
}

// "AB:CD ..." and "abcd..." are the same fingerprint.
std::string plain_hex(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (std::isxdigit(static_cast<unsigned char>(c))) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

} // namespace

TlsStream::TlsStream() : impl_(std::make_unique<Impl>()) {}
TlsStream::~TlsStream() = default;

bool TlsStream::available() { return true; }

bool TlsStream::start(net::Socket sock, const std::string& host, const std::string& pin,
                      const std::function<bool()>& give_up, std::string& why, std::string& fingerprint) {
    Impl& d = *impl_;
    d.ctx = SSL_CTX_new(TLS_client_method());
    if (d.ctx) {
        SSL_CTX_set_min_proto_version(d.ctx, TLS1_2_VERSION);
        SSL_CTX_set_mode(d.ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
        trust_this_computers_authorities(d.ctx);
        d.ssl = SSL_new(d.ctx);
    }
    if (!d.ssl) {
        why = "TLS could not start";
        return false;
    }
    // The handshake goes on whatever the certificate says; the verdict is read below, before a word is
    // sent, so that a certificate the person has pinned can be accepted.
    SSL_set_verify(d.ssl, SSL_VERIFY_NONE, nullptr);
    X509_VERIFY_PARAM* param = SSL_get0_param(d.ssl);
    X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    if (X509_VERIFY_PARAM_set1_ip_asc(param, host.c_str()) != 1) {          // not an address, so a name
        ERR_clear_error();
        if (X509_VERIFY_PARAM_set1_host(param, host.c_str(), host.size()) != 1 ||
            SSL_set_tlsext_host_name(d.ssl, host.c_str()) != 1) {
            why = "TLS could not use the name " + host;
            return false;
        }
    }
    SSL_set_fd(d.ssl, static_cast<int>(sock));

    for (int rc; (rc = SSL_connect(d.ssl)) != 1;) {
        const int e = SSL_get_error(d.ssl, rc);
        if ((e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) || give_up()) {
            why = "no TLS connection with " + host + "; is this the server's TLS port?";
            ERR_clear_error();
            return false;
        }
        net::wait(sock, e == SSL_ERROR_WANT_READ, e == SSL_ERROR_WANT_WRITE, 50);
    }

    X509* cert = SSL_get1_peer_certificate(d.ssl);
    fingerprint = cert ? sha256_of(cert) : std::string();
    X509_free(cert);
    const long verdict = SSL_get_verify_result(d.ssl);
    const bool pinned = !fingerprint.empty() && plain_hex(pin) == fingerprint;
    if (fingerprint.empty() || (verdict != X509_V_OK && !pinned)) {
        why = "the certificate of " + host + " cannot be trusted (" +
              (fingerprint.empty() ? "it has none" : X509_verify_cert_error_string(verdict)) +
              "), so nothing was sent" + (fingerprint.empty() ? "" : "; its SHA-256 is " + fingerprint);
        return false;
    }
    d.usable = true;
    return true;
}

int TlsStream::write(const void* data, size_t len) {
    ERR_clear_error();
    const int n = SSL_write(impl_->ssl, data, static_cast<int>(std::min<size_t>(len, 16384)));
    const int e = n > 0 ? SSL_ERROR_NONE : SSL_get_error(impl_->ssl, n);
    impl_->write_wants_read = e == SSL_ERROR_WANT_READ;
    if (n > 0) return n;
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return 0;
    impl_->usable = false;
    return -1;
}

int TlsStream::read(void* data, size_t len) {
    ERR_clear_error();
    const int n = SSL_read(impl_->ssl, data, static_cast<int>(std::min<size_t>(len, 1u << 20)));
    if (n > 0) return n;
    const int e = SSL_get_error(impl_->ssl, n);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return 0;
    impl_->usable = false;
    return -1;
}

bool TlsStream::write_waits_for_read() const { return impl_->write_wants_read; }

void TlsStream::finish() {
    if (impl_->usable) SSL_shutdown(impl_->ssl);
    impl_->usable = false;
    ERR_clear_error();
}

#else // !OPENVCHAT_HAS_OPENSSL

struct TlsStream::Impl {};
TlsStream::TlsStream() = default;
TlsStream::~TlsStream() = default;
bool TlsStream::available() { return false; }
bool TlsStream::start(net::Socket, const std::string&, const std::string&, const std::function<bool()>&,
                      std::string& why, std::string&) {
    why = "this build of OpenVChat has no TLS";
    return false;
}
int TlsStream::write(const void*, size_t) { return -1; }
int TlsStream::read(void*, size_t) { return -1; }
bool TlsStream::write_waits_for_read() const { return false; }
void TlsStream::finish() {}

#endif

} // namespace openvchat

#endif // !__EMSCRIPTEN__
