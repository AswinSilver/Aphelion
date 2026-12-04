/* Target the OpenSSL 3.0 API surface so this file also builds against OpenSSL
 * 4.x.  OpenSSL 4.0/4.1 deprecate SSL_set1_host(), X509_cmp_current_time(),
 * and the standalone X509_check_*() helpers; their recommended replacements
 * either require a different verification flow or do not expose the same
 * standalone leaf-certificate query.  The functions remain available in 4.x,
 * so declare the 3.0 compatibility level instead of scattering version
 * checks or disabling deprecation warnings globally. */
#ifndef OPENSSL_API_COMPAT
#define OPENSSL_API_COMPAT 0x30000000L
#endif

#include "ansl_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static void tls_drain_error(const char *context, char *buffer, size_t size) {
    unsigned long code = ERR_get_error();
    if (code == 0ul) {
        (void)snprintf(buffer, size, "%s", context);
    } else {
        char detail[160];
        ERR_error_string_n(code, detail, sizeof(detail));
        (void)snprintf(buffer, size, "%s: %s", context, detail);
    }
    ERR_clear_error();
}

static void tls_time_text(const ASN1_TIME *time, char *buffer, size_t size) {
    struct tm value;
    if (time == NULL || ASN1_TIME_to_tm(time, &value) != 1) {
        if (size != 0u) buffer[0] = '\0';
        return;
    }
    (void)snprintf(buffer, size, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                   value.tm_year + 1900, value.tm_mon + 1, value.tm_mday,
                   value.tm_hour, value.tm_min, value.tm_sec);
}

static bool tls_certificate_self_signed(X509 *certificate) {
    EVP_PKEY *key;
    bool result = false;
    if (certificate == NULL ||
        X509_NAME_cmp(X509_get_subject_name(certificate),
                      X509_get_issuer_name(certificate)) != 0) {
        return false;
    }
    key = X509_get_pubkey(certificate);
    if (key != NULL) {
        result = X509_verify(certificate, key) == 1;
        EVP_PKEY_free(key);
    }
    return result;
}

static void tls_name_text(const X509_NAME *name, char *buffer, size_t size) {
    BIO *bio;
    char *data = NULL;
    long length;
    if (name == NULL || size == 0u) {
        if (size != 0u) buffer[0] = '\0';
        return;
    }
    bio = BIO_new(BIO_s_mem());
    if (bio == NULL) {
        buffer[0] = '\0';
        return;
    }
    if (X509_NAME_print_ex(bio, name, 0, XN_FLAG_RFC2253) < 0) {
        BIO_free(bio);
        buffer[0] = '\0';
        return;
    }
    length = BIO_get_mem_data(bio, &data);
    if (data == NULL || length <= 0) {
        buffer[0] = '\0';
        BIO_free(bio);
        return;
    }
    if ((size_t)length >= size) length = (long)size - 1;
    memcpy(buffer, data, (size_t)length);
    buffer[length] = '\0';
    BIO_free(bio);
}

static int tls_verify_callback(int preverify_ok, X509_STORE_CTX *context) {
    SSL *ssl = X509_STORE_CTX_get_ex_data(
        context, SSL_get_ex_data_X509_STORE_CTX_idx());
    AnslTlsConnection *connection =
        ssl != NULL ? SSL_get_app_data(ssl) : NULL;
    int error;
    if (connection == NULL || preverify_ok) return 1;
    error = X509_STORE_CTX_get_error(context);
    if (connection->verify_result == X509_V_OK) {
        connection->verify_result = error;
        (void)snprintf(connection->verify_error,
                       sizeof(connection->verify_error), "%s",
                       X509_verify_cert_error_string(error));
    }
    if (error == X509_V_ERR_CERT_HAS_EXPIRED ||
        error == X509_V_ERR_CRL_HAS_EXPIRED ||
        error == X509_V_ERR_CERT_NOT_YET_VALID) {
        connection->expired = true;
    }
    /* Continue the handshake so the certificate can still be inspected.  The
     * failure is never hidden: it is reported in verify_state/verified. */
    return 1;
}

void ansl_tls_connection_init(AnslTlsConnection *connection) {
    memset(connection, 0, sizeof(*connection));
    connection->socket = ANSL_INVALID_SOCKET;
    connection->verify_result = X509_V_OK;
    (void)snprintf(connection->verify_state,
                   sizeof(connection->verify_state), "not-checked");
}

void ansl_tls_close(AnslTlsConnection *connection) {
    if (connection == NULL) return;
    if (connection->session != NULL) {
        if (connection->handshake_complete) {
            (void)SSL_shutdown((SSL *)connection->session);
        }
        SSL_free((SSL *)connection->session);
        connection->session = NULL;
    }
    if (connection->context != NULL) {
        SSL_CTX_free((SSL_CTX *)connection->context);
        connection->context = NULL;
    }
    if (connection->certificate != NULL) {
        X509_free((X509 *)connection->certificate);
        connection->certificate = NULL;
    }
    if (connection->socket != ANSL_INVALID_SOCKET) {
        ansl_socket_close(connection->socket);
        connection->socket = ANSL_INVALID_SOCKET;
    }
    if (connection->tcp_connected) {
        connection->tcp_connected = false;
    }
}

/* ------------------------------------------------------------------------- */
/* Connect                                                                   */
/* ------------------------------------------------------------------------- */

bool ansl_tls_connect(const char *host, size_t length, int port,
                      int timeout_ms, bool verify,
                      AnslTlsConnection *connection) {
    SSL_CTX *context = NULL;
    SSL *session = NULL;
    X509 *certificate = NULL;
    char detail[192];
    uint64_t deadline;
    AnslConnectOutcome outcome;
    bool host_is_ip;
    AnslIp parsed_host;
    STACK_OF(X509) *chain;

    ansl_tls_connection_init(connection);
    if (!ansl_host_validate(host, length, true, connection->error,
                            sizeof(connection->error))) {
        return false;
    }
    host_is_ip = ansl_ip_parse(host, length, &parsed_host);
    outcome = ansl_tcp_connect(host, length, port, timeout_ms,
                               &connection->socket, connection->address,
                               sizeof(connection->address), detail,
                               sizeof(detail));
    if (outcome != ANSL_CONNECT_OPEN) {
        (void)snprintf(connection->error, sizeof(connection->error),
                       "TCP connection %s: %s",
                       outcome == ANSL_CONNECT_CLOSED
                           ? "refused"
                           : (outcome == ANSL_CONNECT_TIMEOUT ? "timed out"
                                                              : "failed"),
                       detail);
        return false;
    }
    connection->tcp_connected = true;
    deadline = ansl_now_ms() + (uint64_t)timeout_ms;

    ERR_clear_error();
    context = SSL_CTX_new(TLS_client_method());
    if (context == NULL) {
        tls_drain_error("could not create the TLS context", connection->error,
                        sizeof(connection->error));
        return true;
    }
    (void)SSL_CTX_set_default_verify_paths(context);
    (void)SSL_CTX_set_mode(context, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    if (verify) {
        SSL_CTX_set_verify(context, SSL_VERIFY_PEER, tls_verify_callback);
        SSL_CTX_set_verify_depth(context, 12);
    } else {
        SSL_CTX_set_verify(context, SSL_VERIFY_NONE, NULL);
        (void)snprintf(connection->verify_state,
                       sizeof(connection->verify_state), "not-checked");
    }
    session = SSL_new(context);
    if (session == NULL) {
        tls_drain_error("could not create the TLS session", connection->error,
                        sizeof(connection->error));
        SSL_CTX_free(context);
        connection->context = NULL;
        return true;
    }
    connection->context = context;
    connection->session = session;
    SSL_set_app_data(session, connection);
    if (SSL_set_fd(session, (int)connection->socket) != 1) {
        tls_drain_error("could not attach the TLS session to the socket",
                        connection->error, sizeof(connection->error));
        return true;
    }
    if (!host_is_ip) {
        char name[ANSL_MAX_HOST + 1u];
        if (length >= sizeof(name)) {
            (void)snprintf(connection->error, sizeof(connection->error),
                           "host is too long for TLS");
            return true;
        }
        memcpy(name, host, length);
        name[length] = '\0';
        if (SSL_set_tlsext_host_name(session, name) != 1) {
            tls_drain_error("could not set the TLS server name",
                            connection->error, sizeof(connection->error));
            return true;
        }
        if (verify && SSL_set1_host(session, name) != 1) {
            tls_drain_error("could not set the TLS verification hostname",
                            connection->error, sizeof(connection->error));
            return true;
        }
    } else if (verify) {
        char name[64];
        if (!ansl_ip_format(&parsed_host, name, sizeof(name)) ||
            X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(session), name) != 1) {
            (void)snprintf(connection->error, sizeof(connection->error),
                           "could not set the TLS verification address");
            return true;
        }
    }

    for (;;) {
        int status;
        int error;
        ERR_clear_error();
        status = SSL_connect(session);
        if (status == 1) {
            connection->handshake_complete = true;
            break;
        }
        error = SSL_get_error(session, status);
        if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
            uint64_t now = ansl_now_ms();
            int ready;
            if (now >= deadline) {
                (void)snprintf(connection->error, sizeof(connection->error),
                               "TLS handshake timed out after %d milliseconds",
                               timeout_ms);
                break;
            }
            ready = ansl_socket_wait(connection->socket,
                                     error == SSL_ERROR_WANT_WRITE,
                                     (int)(deadline - now));
            if (ready == 0) {
                (void)snprintf(connection->error, sizeof(connection->error),
                               "TLS handshake timed out after %d milliseconds",
                               timeout_ms);
                break;
            }
            if (ready < 0) {
                (void)snprintf(connection->error, sizeof(connection->error),
                               "TLS handshake failed while waiting for the peer");
                break;
            }
            continue;
        }
        if (verify && connection->verify_result != X509_V_OK) {
            (void)snprintf(connection->error, sizeof(connection->error),
                           "TLS certificate verification failed: %s",
                           connection->verify_error);
        } else {
            tls_drain_error("TLS handshake failed", connection->error,
                            sizeof(connection->error));
        }
        break;
    }

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    certificate = SSL_get1_peer_certificate(session);
#else
    certificate = SSL_get_peer_certificate(session);
#endif
    if (certificate != NULL) {
        connection->certificate = certificate;
        connection->certificate_retrieved = true;
        tls_name_text(X509_get_subject_name(certificate), connection->subject,
                      sizeof(connection->subject));
        tls_name_text(X509_get_issuer_name(certificate), connection->issuer,
                      sizeof(connection->issuer));
        tls_time_text(X509_get0_notBefore(certificate), connection->not_before,
                      sizeof(connection->not_before));
        tls_time_text(X509_get0_notAfter(certificate), connection->not_after,
                      sizeof(connection->not_after));
        connection->self_signed =
            tls_certificate_self_signed(certificate);
        if (X509_cmp_current_time(X509_get0_notAfter(certificate)) < 0) {
            connection->expired = true;
        }
        if (host_is_ip) {
            char name[64];
            if (ansl_ip_format(&parsed_host, name, sizeof(name))) {
                connection->hostname_match =
                    X509_check_ip_asc(certificate, name, 0) == 1;
            }
        } else {
            connection->hostname_match =
                X509_check_host(certificate, host, length, 0, NULL) == 1;
        }
        chain = SSL_get_peer_cert_chain(session);
        connection->chain_depth =
            chain != NULL ? sk_X509_num(chain) : 1;
    }
    if (connection->handshake_complete) {
        const char *version = SSL_get_version(session);
        const char *cipher = SSL_get_cipher_name(session);
        (void)snprintf(connection->protocol, sizeof(connection->protocol),
                       "%s", version != NULL ? version : "unknown");
        (void)snprintf(connection->cipher, sizeof(connection->cipher), "%s",
                       cipher != NULL ? cipher : "unknown");
        if (verify) {
            if (connection->verify_result == X509_V_OK) {
                connection->verified = true;
                connection->expired = false;
                (void)snprintf(connection->verify_state,
                               sizeof(connection->verify_state), "verified");
                (void)snprintf(connection->verify_error,
                               sizeof(connection->verify_error), "ok");
            } else {
                (void)snprintf(connection->verify_state,
                               sizeof(connection->verify_state), "failed");
            }
        }
    } else if (verify && connection->verify_result == X509_V_OK) {
        (void)snprintf(connection->verify_state,
                       sizeof(connection->verify_state), "failed");
        if (connection->error[0] == '\0') {
            (void)snprintf(connection->error, sizeof(connection->error),
                           "TLS handshake did not complete");
        }
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Record I/O                                                                */
/* ------------------------------------------------------------------------- */

long ansl_tls_read(AnslTlsConnection *connection, char *buffer, size_t capacity,
                   uint64_t deadline_ms, char *error, size_t error_size) {
    SSL *session;
    if (connection == NULL || connection->session == NULL) {
        (void)ansl_error(error, error_size, "TLS session is not available");
        return -1;
    }
    if (capacity == 0u) return 0;
    if (capacity > (size_t)INT_MAX) capacity = (size_t)INT_MAX;
    session = (SSL *)connection->session;
    for (;;) {
        int status;
        int code;
        ERR_clear_error();
        status = SSL_read(session, buffer, (int)capacity);
        if (status > 0) return (long)status;
        code = SSL_get_error(session, status);
        if (code == SSL_ERROR_WANT_READ || code == SSL_ERROR_WANT_WRITE) {
            uint64_t now = ansl_now_ms();
            int ready;
            if (now >= deadline_ms) return -2;
            ready = ansl_socket_wait(connection->socket,
                                     code == SSL_ERROR_WANT_WRITE,
                                     (int)(deadline_ms - now));
            if (ready == 0) return -2;
            if (ready < 0) {
                (void)ansl_error(error, error_size,
                                 "TLS read failed while waiting for the peer");
                return -1;
            }
            continue;
        }
        if (code == SSL_ERROR_ZERO_RETURN) return 0;
        tls_drain_error("TLS read failed", error, error_size);
        return -1;
    }
}

long ansl_tls_write(AnslTlsConnection *connection, const char *data,
                    size_t length, uint64_t deadline_ms, char *error,
                    size_t error_size) {
    SSL *session;
    size_t written = 0u;
    if (connection == NULL || connection->session == NULL) {
        (void)ansl_error(error, error_size, "TLS session is not available");
        return -1;
    }
    session = (SSL *)connection->session;
    while (written < length) {
        size_t chunk = length - written;
        int status;
        int code;
        if (chunk > (size_t)INT_MAX) chunk = (size_t)INT_MAX;
        ERR_clear_error();
        status = SSL_write(session, data + written, (int)chunk);
        if (status > 0) {
            written += (size_t)status;
            continue;
        }
        code = SSL_get_error(session, status);
        if (code == SSL_ERROR_WANT_READ || code == SSL_ERROR_WANT_WRITE) {
            uint64_t now = ansl_now_ms();
            int ready;
            if (now >= deadline_ms) {
                (void)ansl_error(error, error_size, "TLS write timed out");
                return -1;
            }
            ready = ansl_socket_wait(connection->socket,
                                     code == SSL_ERROR_WANT_WRITE,
                                     (int)(deadline_ms - now));
            if (ready == 0) {
                (void)ansl_error(error, error_size, "TLS write timed out");
                return -1;
            }
            if (ready < 0) {
                (void)ansl_error(error, error_size,
                                 "TLS write failed while waiting for the peer");
                return -1;
            }
            continue;
        }
        tls_drain_error("TLS write failed", error, error_size);
        return -1;
    }
    return (long)written;
}

bool ansl_tls_certificate_pem(AnslTlsConnection *connection, char **pem,
                              size_t *length, char *error, size_t error_size) {
    BIO *bio;
    char *data = NULL;
    long available;
    char *copy;
    if (connection == NULL || connection->certificate == NULL) {
        return ansl_error(error, error_size,
                          "no certificate was retrieved from the peer");
    }
    bio = BIO_new(BIO_s_mem());
    if (bio == NULL) {
        return ansl_error(error, error_size,
                          "out of memory creating the certificate buffer");
    }
    if (PEM_write_bio_X509(bio, (X509 *)connection->certificate) != 1) {
        BIO_free(bio);
        return ansl_error(error, error_size,
                          "could not encode the peer certificate");
    }
    available = BIO_get_mem_data(bio, &data);
    if (available <= 0 || data == NULL) {
        BIO_free(bio);
        return ansl_error(error, error_size,
                          "could not encode the peer certificate");
    }
    copy = ansl_strdup(data, (size_t)available);
    BIO_free(bio);
    if (copy == NULL) {
        return ansl_error(error, error_size,
                          "out of memory copying the peer certificate");
    }
    *pem = copy;
    *length = (size_t)available;
    return true;
}

/* ------------------------------------------------------------------------- */
/* Public wrappers                                                           */
/* ------------------------------------------------------------------------- */

static bool tls_fill_report(AnslTlsConnection *connection, AnslReport *report) {
    const char *state = connection->handshake_complete
                            ? "ok"
                            : (connection->tcp_connected ? "handshake-failed"
                                                         : "connect-failed");
    if (!ansl_report_add(report, "state", state)) return false;
    if (!ansl_report_add(report, "address", connection->address)) return false;
    if (!ansl_report_add(report, "protocol", connection->protocol) ||
        !ansl_report_add(report, "cipher", connection->cipher) ||
        !ansl_report_add(report, "verify_state", connection->verify_state) ||
        !ansl_report_add(report, "verified",
                         connection->verified ? "yes" : "no")) {
        return false;
    }
    if (connection->verify_result != X509_V_OK) {
        if (!ansl_report_add_whole(report, "verify_code",
                                   (int64_t)connection->verify_result) ||
            !ansl_report_add(report, "verify_error",
                             connection->verify_error)) {
            return false;
        }
    } else {
        if (!ansl_report_add_whole(report, "verify_code", 0) ||
            !ansl_report_add(report, "verify_error", "ok")) {
            return false;
        }
    }
    if (!ansl_report_add(report, "subject", connection->subject) ||
        !ansl_report_add(report, "issuer", connection->issuer) ||
        !ansl_report_add(report, "not_before", connection->not_before) ||
        !ansl_report_add(report, "not_after", connection->not_after) ||
        !ansl_report_add(report, "expired",
                         connection->expired ? "yes" : "no") ||
        !ansl_report_add(report, "self_signed",
                         connection->self_signed ? "yes" : "no") ||
        !ansl_report_add(report, "hostname_match",
                         connection->hostname_match ? "yes" : "no") ||
        !ansl_report_add_whole(report, "chain_depth",
                               connection->chain_depth)) {
        return false;
    }
    if (!ansl_report_add(report, "certificate_retrieved",
                         connection->certificate_retrieved ? "yes" : "no") ||
        !ansl_report_add(report, "error", connection->error)) {
        return false;
    }
    return true;
}

static bool tls_inspect(const AphelionValue *arguments, size_t index,
                        int port, int timeout_ms, AphelionValue *result,
                        char *error, size_t error_size) {
    const char *host;
    size_t host_length;
    AnslTlsConnection connection;
    AnslReport report;
    bool ok;
    if (!ansl_text_arg(&arguments[index], &host, &host_length)) {
        return ansl_error(error, error_size, "tls_inspect expects a text host");
    }
    if (!ansl_host_validate(host, host_length, true, error, error_size)) {
        return false;
    }
    ansl_tls_connection_init(&connection);
    (void)ansl_tls_connect(host, host_length, port, timeout_ms, true,
                           &connection);
    ansl_report_init(&report);
    ok = tls_fill_report(&connection, &report);
    ansl_tls_close(&connection);
    if (!ok) {
        ansl_report_free(&report);
        return ansl_error(error, error_size,
                          "out of memory building the TLS report");
    }
    return ansl_report_finish(&report, result, error, error_size);
}

bool ansl_invoke_tls_inspect(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size) {
    int port;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    return tls_inspect(arguments, 0u, port, ANSL_DEFAULT_TLS_TIMEOUT_MS,
                       result, error, error_size);
}

bool ansl_invoke_tls_inspect_timeout(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size) {
    int port;
    int timeout;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_timeout_arg(&arguments[2], &timeout, error, error_size))
        return false;
    return tls_inspect(arguments, 0u, port, timeout, result, error,
                       error_size);
}

static bool tls_verify_signal(const AphelionValue *arguments, size_t index,
                              int port, int timeout_ms, AphelionValue *result,
                              char *error, size_t error_size) {
    const char *host;
    size_t host_length;
    AnslTlsConnection connection;
    bool connected;
    bool verified;
    if (!ansl_text_arg(&arguments[index], &host, &host_length)) {
        return ansl_error(error, error_size, "tls_verify expects a text host");
    }
    if (!ansl_host_validate(host, host_length, true, error, error_size)) {
        return false;
    }
    ansl_tls_connection_init(&connection);
    connected = ansl_tls_connect(host, host_length, port, timeout_ms, true,
                                 &connection);
    if (!connected) {
        (void)snprintf(error, error_size, "%s",
                       connection.error[0] != '\0' ? connection.error
                                                   : "TLS connection failed");
        ansl_tls_close(&connection);
        return false;
    }
    if (!connection.handshake_complete) {
        (void)snprintf(error, error_size, "%s",
                       connection.error[0] != '\0'
                           ? connection.error
                           : "TLS handshake did not complete");
        ansl_tls_close(&connection);
        return false;
    }
    verified = connection.verified;
    ansl_tls_close(&connection);
    return ansl_make_signal(verified, result);
}

bool ansl_invoke_tls_verify(const AphelionValue *arguments,
                            size_t argument_count, AphelionValue *result,
                            char *error, size_t error_size) {
    int port;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    return tls_verify_signal(arguments, 0u, port, ANSL_DEFAULT_TLS_TIMEOUT_MS,
                             result, error, error_size);
}

bool ansl_invoke_tls_verify_timeout(const AphelionValue *arguments,
                                    size_t argument_count,
                                    AphelionValue *result, char *error,
                                    size_t error_size) {
    int port;
    int timeout;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_timeout_arg(&arguments[2], &timeout, error, error_size))
        return false;
    return tls_verify_signal(arguments, 0u, port, timeout, result, error,
                             error_size);
}

static bool tls_pem_invoke(const AphelionValue *arguments, size_t index,
                           int port, int timeout_ms, AphelionValue *result,
                           char *error, size_t error_size) {
    const char *host;
    size_t host_length;
    AnslTlsConnection connection;
    char *pem = NULL;
    size_t pem_length = 0u;
    bool ok;
    if (!ansl_text_arg(&arguments[index], &host, &host_length)) {
        return ansl_error(error, error_size,
                          "tls_certificate_pem expects a text host");
    }
    if (!ansl_host_validate(host, host_length, true, error, error_size)) {
        return false;
    }
    ansl_tls_connection_init(&connection);
    (void)ansl_tls_connect(host, host_length, port, timeout_ms, false,
                           &connection);
    if (!connection.tcp_connected) {
        (void)snprintf(error, error_size, "%s", connection.error);
        ansl_tls_close(&connection);
        return false;
    }
    if (!connection.handshake_complete) {
        (void)snprintf(error, error_size, "%s",
                       connection.error[0] != '\0'
                           ? connection.error
                           : "TLS handshake did not complete");
        ansl_tls_close(&connection);
        return false;
    }
    ok = ansl_tls_certificate_pem(&connection, &pem, &pem_length, error,
                                  error_size);
    ansl_tls_close(&connection);
    if (!ok) return false;
    ok = ansl_make_text(pem, pem_length, result, error, error_size);
    free(pem);
    return ok;
}

bool ansl_invoke_tls_certificate_pem(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size) {
    int port;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    return tls_pem_invoke(arguments, 0u, port, ANSL_DEFAULT_TLS_TIMEOUT_MS,
                          result, error, error_size);
}

bool ansl_invoke_tls_certificate_pem_timeout(const AphelionValue *arguments,
                                             size_t argument_count,
                                             AphelionValue *result,
                                             char *error, size_t error_size) {
    int port;
    int timeout;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_timeout_arg(&arguments[2], &timeout, error, error_size))
        return false;
    return tls_pem_invoke(arguments, 0u, port, timeout, result, error,
                          error_size);
}
