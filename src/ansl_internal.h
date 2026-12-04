#ifndef APHELION_ANSL_INTERNAL_H
#define APHELION_ANSL_INTERNAL_H

/*
 * ANSL - Aphelion Network Security Library.
 *
 * ANSL is a compiled-in native module, like ACSL.  It exposes one public
 * namespace (`ansl`) and is split internally into IP utilities, DNS, TCP
 * diagnostics, TLS inspection, and HTTP inspection.
 *
 * The module is deliberately defensive: every network operation is bounded by
 * an explicit timeout, every buffer has a fixed upper limit, and functions that
 * diagnose a remote endpoint return a report instead of throwing away the
 * partial observations they managed to collect.
 */

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#else
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif

#include "aphelion/native.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET AnslSocket;
#define ANSL_INVALID_SOCKET INVALID_SOCKET
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
typedef int AnslSocket;
#define ANSL_INVALID_SOCKET (-1)
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ANSL_MAX_HOST 253u
/* POSIX permits reverse names up to NI_MAXHOST (1025); the macro is hidden by
 * strict C mode on some libc versions, so ANSL names the size itself. */
#define ANSL_MAX_REVERSE_NAME 1025u
#define ANSL_MAX_URL 2048u
#define ANSL_MAX_ADDRESSES 64u
#define ANSL_MAX_HEADER_BYTES (16u * 1024u)
#define ANSL_MAX_RESPONSE_BYTES (64u * 1024u)
#define ANSL_MAX_HEADERS 64u
#define ANSL_MAX_HEADER_NAME 64u
#define ANSL_MAX_HEADER_VALUE 1024u
#define ANSL_MAX_REDIRECTS 10
#define ANSL_DEFAULT_DNS_TIMEOUT_MS 5000
#define ANSL_DEFAULT_TCP_TIMEOUT_MS 3000
#define ANSL_DEFAULT_TLS_TIMEOUT_MS 5000
#define ANSL_DEFAULT_HTTP_TIMEOUT_MS 5000
#define ANSL_DEFAULT_HTTP_REDIRECTS 5
#define ANSL_MIN_TIMEOUT_MS 1
#define ANSL_MAX_TIMEOUT_MS 60000

/* ------------------------------------------------------------------------- */
/* Buffers and reports                                                       */
/* ------------------------------------------------------------------------- */

typedef struct AnslBuffer {
    char *data;
    size_t length;
    size_t capacity;
} AnslBuffer;

typedef struct AnslReport {
    AnslBuffer buffer;
} AnslReport;

void ansl_buffer_init(AnslBuffer *buffer);
void ansl_buffer_free(AnslBuffer *buffer);
bool ansl_buffer_append(AnslBuffer *buffer, const char *data, size_t length);
bool ansl_buffer_append_cstr(AnslBuffer *buffer, const char *text);
bool ansl_buffer_appendf(AnslBuffer *buffer, const char *format, ...);

void ansl_report_init(AnslReport *report);
void ansl_report_free(AnslReport *report);
bool ansl_report_add(AnslReport *report, const char *key, const char *value);
bool ansl_report_addf(AnslReport *report, const char *key,
                      const char *format, ...);
bool ansl_report_add_whole(AnslReport *report, const char *key, int64_t value);
bool ansl_report_finish(AnslReport *report, AphelionValue *result,
                        char *error, size_t error_size);

/* Return a pointer/length into a `key=value` report line, or false if the key
 * is absent.  Keys are compared exactly and must not contain '=' or newlines. */
bool ansl_report_get(const char *report, size_t report_length,
                     const char *key, size_t key_length,
                     const char **value, size_t *value_length);

/* ------------------------------------------------------------------------- */
/* Native argument/result helpers                                            */
/* ------------------------------------------------------------------------- */

bool ansl_error(char *error, size_t error_size, const char *format, ...);
bool ansl_text_arg(const AphelionValue *value, const char **data, size_t *length);
bool ansl_whole_arg(const AphelionValue *value, int64_t *number);
bool ansl_make_text(const char *data, size_t length, AphelionValue *result,
                    char *error, size_t error_size);
bool ansl_make_signal(bool value, AphelionValue *result);
bool ansl_make_text_list(const char *const *items, size_t count,
                         AphelionValue *result, char *error, size_t error_size);

bool ansl_timeout_arg(const AphelionValue *value, int *timeout_ms,
                      char *error, size_t error_size);
bool ansl_port_arg(const AphelionValue *value, int *port,
                   char *error, size_t error_size);

char *ansl_strdup(const char *text, size_t length);
void ansl_free_strings(char **items, size_t count);

/* ------------------------------------------------------------------------- */
/* IP utilities                                                              */
/* ------------------------------------------------------------------------- */

typedef struct AnslIp {
    int version; /* 4 or 6 */
    unsigned char bytes[16];
} AnslIp;

bool ansl_net_init(char *error, size_t error_size);
bool ansl_ip_parse(const char *text, size_t length, AnslIp *ip);
bool ansl_ip_format(const AnslIp *ip, char *buffer, size_t buffer_size);
bool ansl_ip_equal(const AnslIp *left, const AnslIp *right);
const char *ansl_ip_class(const AnslIp *ip);
bool ansl_ip_is_private(const AnslIp *ip);
bool ansl_ip_to_sockaddr(const AnslIp *ip, int port,
                         struct sockaddr_storage *storage, socklen_t *length);
bool ansl_host_validate(const char *host, size_t length, bool allow_ip,
                        char *error, size_t error_size);

bool ansl_cidr_parse(const char *text, size_t length, AnslIp *address,
                     unsigned *prefix);
void ansl_ip_mask(const AnslIp *address, unsigned prefix, AnslIp *mask);
void ansl_ip_network(const AnslIp *address, unsigned prefix, AnslIp *network);
void ansl_ip_last(const AnslIp *address, unsigned prefix, AnslIp *last);
void ansl_ip_increment(AnslIp *ip);
void ansl_ip_decrement(AnslIp *ip);
bool ansl_address_count(const AnslIp *address, unsigned prefix,
                        char *buffer, size_t buffer_size);

/* ------------------------------------------------------------------------- */
/* DNS                                                                       */
/* ------------------------------------------------------------------------- */

bool ansl_dns_lookup(const char *host, size_t length, int family,
                     int timeout_ms, char ***addresses, size_t *count,
                     char *error, size_t error_size);
bool ansl_dns_reverse(const char *ip, size_t length, int timeout_ms,
                      char *name, size_t name_size,
                      char *error, size_t error_size);

/* ------------------------------------------------------------------------- */
/* Sockets and TCP                                                           */
/* ------------------------------------------------------------------------- */

typedef enum AnslConnectOutcome {
    ANSL_CONNECT_OPEN = 0,
    ANSL_CONNECT_CLOSED,
    ANSL_CONNECT_TIMEOUT,
    ANSL_CONNECT_ERROR
} AnslConnectOutcome;

uint64_t ansl_now_ms(void);
void ansl_socket_close(AnslSocket socket);
bool ansl_socket_set_nonblocking(AnslSocket socket, char *error,
                                 size_t error_size);
int ansl_socket_wait(AnslSocket socket, bool writable, int timeout_ms);
AnslConnectOutcome ansl_tcp_connect(const char *host, size_t length, int port,
                                    int timeout_ms, AnslSocket *socket,
                                    char *address, size_t address_size,
                                    char *detail, size_t detail_size);
bool ansl_socket_send_all(AnslSocket socket, const char *data, size_t length,
                          uint64_t deadline_ms, char *error,
                          size_t error_size);
/* Return bytes read, 0 on orderly shutdown, -1 on error, -2 on timeout. */
long ansl_socket_recv(AnslSocket socket, char *buffer, size_t capacity,
                      uint64_t deadline_ms, char *error, size_t error_size);

/* ------------------------------------------------------------------------- */
/* TLS                                                                       */
/* ------------------------------------------------------------------------- */

typedef struct AnslTlsConnection {
    AnslSocket socket;
    void *context;   /* SSL_CTX *, owned */
    void *session;   /* SSL *, owned */
    void *certificate; /* X509 *, owned */
    bool tcp_connected;
    bool handshake_complete;
    bool certificate_retrieved;
    bool verified;
    bool expired;
    bool hostname_match;
    bool self_signed;
    long verify_result;
    char verify_state[32];
    char verify_error[160];
    char address[64];
    char protocol[32];
    char cipher[128];
    char subject[512];
    char issuer[512];
    char not_before[64];
    char not_after[64];
    int chain_depth;
    char error[256];
} AnslTlsConnection;

void ansl_tls_connection_init(AnslTlsConnection *connection);
/* Connect TCP and attempt the TLS handshake.  When `verify` is true the peer
 * chain and hostname are validated; a verification failure is recorded in the
 * connection instead of silently aborting the handshake, so the certificate
 * details remain available.  The connection object is always safe to pass to
 * ansl_tls_close; partial observations remain available. */
bool ansl_tls_connect(const char *host, size_t length, int port,
                      int timeout_ms, bool verify,
                      AnslTlsConnection *connection);
void ansl_tls_close(AnslTlsConnection *connection);
long ansl_tls_read(AnslTlsConnection *connection, char *buffer, size_t capacity,
                   uint64_t deadline_ms, char *error, size_t error_size);
long ansl_tls_write(AnslTlsConnection *connection, const char *data,
                    size_t length, uint64_t deadline_ms, char *error,
                    size_t error_size);
/* Return the leaf certificate as PEM.  Unlike tls_inspect/tls_verify this is a
 * retrieval-only helper and does not validate the certificate. */
bool ansl_tls_certificate_pem(AnslTlsConnection *connection, char **pem,
                              size_t *length, char *error, size_t error_size);

/* ------------------------------------------------------------------------- */
/* Public invoke wrappers                                                    */
/* ------------------------------------------------------------------------- */

bool ansl_invoke_is_ipv4(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size);
bool ansl_invoke_is_ipv6(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size);
bool ansl_invoke_is_ip(const AphelionValue *arguments, size_t argument_count,
                       AphelionValue *result, char *error, size_t error_size);
bool ansl_invoke_is_private_ip(const AphelionValue *arguments,
                               size_t argument_count, AphelionValue *result,
                               char *error, size_t error_size);
bool ansl_invoke_ip_version(const AphelionValue *arguments,
                            size_t argument_count, AphelionValue *result,
                            char *error, size_t error_size);
bool ansl_invoke_ip_class(const AphelionValue *arguments,
                          size_t argument_count, AphelionValue *result,
                          char *error, size_t error_size);
bool ansl_invoke_normalize_ip(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size);
bool ansl_invoke_cidr_info(const AphelionValue *arguments,
                           size_t argument_count, AphelionValue *result,
                           char *error, size_t error_size);
bool ansl_invoke_network_address(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size);
bool ansl_invoke_broadcast_address(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size);
bool ansl_invoke_subnet_mask(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size);
bool ansl_invoke_ip_in_range(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size);

bool ansl_invoke_resolve(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size);
bool ansl_invoke_resolve_timeout(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size);
bool ansl_invoke_resolve_ipv4(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size);
bool ansl_invoke_resolve_ipv4_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size);
bool ansl_invoke_resolve_ipv6(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size);
bool ansl_invoke_resolve_ipv6_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size);
bool ansl_invoke_reverse(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size);
bool ansl_invoke_reverse_timeout(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size);

bool ansl_invoke_tcp_check(const AphelionValue *arguments,
                           size_t argument_count, AphelionValue *result,
                           char *error, size_t error_size);
bool ansl_invoke_tcp_check_timeout(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size);

bool ansl_invoke_tls_inspect(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size);
bool ansl_invoke_tls_inspect_timeout(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size);
bool ansl_invoke_tls_verify(const AphelionValue *arguments,
                            size_t argument_count, AphelionValue *result,
                            char *error, size_t error_size);
bool ansl_invoke_tls_verify_timeout(const AphelionValue *arguments,
                                    size_t argument_count,
                                    AphelionValue *result, char *error,
                                    size_t error_size);
bool ansl_invoke_tls_certificate_pem(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size);
bool ansl_invoke_tls_certificate_pem_timeout(const AphelionValue *arguments,
                                             size_t argument_count,
                                             AphelionValue *result,
                                             char *error, size_t error_size);

bool ansl_invoke_http_inspect(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size);
bool ansl_invoke_http_inspect_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size);
bool ansl_invoke_http_inspect_path(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size);
bool ansl_invoke_http_inspect_path_timeout(const AphelionValue *arguments,
                                           size_t argument_count,
                                           AphelionValue *result, char *error,
                                           size_t error_size);

bool ansl_invoke_report_field(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size);

#ifdef __cplusplus
}
#endif

#endif /* APHELION_ANSL_INTERNAL_H */
