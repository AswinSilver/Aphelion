#include "ansl_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#endif

/* ------------------------------------------------------------------------- */
/* Connect                                                                   */
/* ------------------------------------------------------------------------- */

static bool connect_error_is_refused(int code) {
#ifdef _WIN32
    return code == WSAECONNREFUSED;
#else
    return code == ECONNREFUSED;
#endif
}

static void connect_error_text(int code, char *buffer, size_t size) {
#ifdef _WIN32
    (void)snprintf(buffer, size, "socket error %d", code);
#else
    const char *text = strerror(code);
    (void)snprintf(buffer, size, "%s", text != NULL ? text : "socket error");
#endif
}

static int socket_error_code(void) {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

AnslConnectOutcome ansl_tcp_connect(const char *host, size_t length, int port,
                                    int timeout_ms, AnslSocket *out_socket,
                                    char *address, size_t address_size,
                                    char *detail, size_t detail_size) {
    char **addresses = NULL;
    size_t count = 0u;
    size_t index;
    uint64_t start = ansl_now_ms();
    uint64_t deadline;
    AnslConnectOutcome outcome = ANSL_CONNECT_ERROR;
    bool any_timeout = false;
    char last_detail[192];

    if (out_socket == NULL) {
        (void)ansl_error(detail, detail_size, "socket storage is missing");
        return ANSL_CONNECT_ERROR;
    }
    *out_socket = ANSL_INVALID_SOCKET;
    if (detail != NULL && detail_size != 0u) detail[0] = '\0';
    if (address != NULL && address_size != 0u) address[0] = '\0';
    last_detail[0] = '\0';
    deadline = start + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
    if (!ansl_net_init(detail, detail_size)) return ANSL_CONNECT_ERROR;
    if (!ansl_dns_lookup(host, length, AF_UNSPEC, timeout_ms, &addresses, &count,
                         detail, detail_size)) {
        return ANSL_CONNECT_ERROR;
    }
    for (index = 0u; index < count; ++index) {
        AnslIp ip;
        struct sockaddr_storage storage;
        socklen_t storage_length = 0;
        AnslSocket candidate;
        uint64_t now;
        int remaining;
        int budget;
        int status;
        int code;

        if (!ansl_ip_parse(addresses[index], strlen(addresses[index]), &ip)) {
            continue;
        }
        if (!ansl_ip_to_sockaddr(&ip, port, &storage, &storage_length)) {
            continue;
        }
        now = ansl_now_ms();
        if (now >= deadline) {
            any_timeout = true;
            break;
        }
        remaining = (int)(deadline - now);
        /* Do not let one unresponsive family consume the entire budget: every
         * remaining address gets a fair share of the time that is left. */
        budget = remaining / (int)(count - index);
        if (budget < 50 && remaining > 50) budget = remaining > 1000 ? 1000
                                                                    : remaining;
        if (budget < 1) budget = 1;
        candidate = socket((int)storage.ss_family, SOCK_STREAM, IPPROTO_TCP);
        if (candidate == ANSL_INVALID_SOCKET) {
            code = socket_error_code();
            connect_error_text(code, last_detail, sizeof(last_detail));
            continue;
        }
        if (!ansl_socket_set_nonblocking(candidate, last_detail,
                                         sizeof(last_detail))) {
            ansl_socket_close(candidate);
            continue;
        }
        status = connect(candidate, (const struct sockaddr *)&storage,
                         storage_length);
        if (status == 0) {
            *out_socket = candidate;
            outcome = ANSL_CONNECT_OPEN;
            if (detail != NULL && detail_size != 0u) {
                (void)snprintf(detail, detail_size, "connected");
            }
            if (address != NULL && address_size != 0u) {
                (void)snprintf(address, address_size, "%s", addresses[index]);
            }
            break;
        }
        code = socket_error_code();
#ifdef _WIN32
        if (code == WSAEWOULDBLOCK || code == WSAEINPROGRESS ||
            code == WSAEALREADY) {
#else
        if (code == EINPROGRESS || code == EWOULDBLOCK || code == EAGAIN ||
            code == EALREADY) {
#endif
            int ready = ansl_socket_wait(candidate, true, budget);
            if (ready == 1) {
                socklen_t error_length = (socklen_t)sizeof(code);
                code = 0;
                if (getsockopt(candidate, SOL_SOCKET, SO_ERROR,
                               (char *)&code, &error_length) != 0) {
                    code = socket_error_code();
                }
                if (code == 0) {
                    *out_socket = candidate;
                    outcome = ANSL_CONNECT_OPEN;
                    if (detail != NULL && detail_size != 0u) {
                        (void)snprintf(detail, detail_size, "connected");
                    }
                    if (address != NULL && address_size != 0u) {
                        (void)snprintf(address, address_size, "%s",
                                       addresses[index]);
                    }
                    break;
                }
                if (connect_error_is_refused(code)) {
                    if (outcome != ANSL_CONNECT_CLOSED) {
                        outcome = ANSL_CONNECT_CLOSED;
                    }
                    (void)snprintf(last_detail, sizeof(last_detail),
                                   "connection refused");
                } else {
                    connect_error_text(code, last_detail,
                                       sizeof(last_detail));
                }
            } else if (ready == 0) {
                any_timeout = true;
                (void)snprintf(last_detail, sizeof(last_detail),
                               "connection timed out");
            } else {
                connect_error_text(socket_error_code(), last_detail,
                                   sizeof(last_detail));
            }
        } else if (connect_error_is_refused(code)) {
            outcome = outcome == ANSL_CONNECT_OPEN ? outcome
                                                   : ANSL_CONNECT_CLOSED;
            (void)snprintf(last_detail, sizeof(last_detail),
                           "connection refused");
        } else {
            connect_error_text(code, last_detail, sizeof(last_detail));
        }
        ansl_socket_close(candidate);
    }
    ansl_free_strings(addresses, count);
    if (outcome != ANSL_CONNECT_OPEN) {
        if (any_timeout && outcome != ANSL_CONNECT_CLOSED) {
            outcome = ANSL_CONNECT_TIMEOUT;
        }
        if (detail != NULL && detail_size != 0u && last_detail[0] != '\0') {
            (void)snprintf(detail, detail_size, "%s", last_detail);
        }
    }
    return outcome;
}

/* ------------------------------------------------------------------------- */
/* Public wrappers                                                           */
/* ------------------------------------------------------------------------- */

static bool tcp_check_report(const AphelionValue *arguments, size_t index,
                             int port, int timeout_ms, AphelionValue *result,
                             char *error, size_t error_size) {
    const char *host;
    size_t host_length;
    AnslSocket socket = ANSL_INVALID_SOCKET;
    char detail[192];
    char address[64];
    AnslReport report;
    uint64_t start;
    uint64_t elapsed;
    AnslConnectOutcome outcome;
    const char *state;

    if (!ansl_text_arg(&arguments[index], &host, &host_length)) {
        return ansl_error(error, error_size, "tcp_check expects a text host");
    }
    if (!ansl_host_validate(host, host_length, true, error, error_size)) {
        return false;
    }
    start = ansl_now_ms();
    outcome = ansl_tcp_connect(host, host_length, port, timeout_ms, &socket,
                               address, sizeof(address), detail,
                               sizeof(detail));
    elapsed = ansl_now_ms() - start;
    if (socket != ANSL_INVALID_SOCKET) ansl_socket_close(socket);
    switch (outcome) {
    case ANSL_CONNECT_OPEN: state = "open"; break;
    case ANSL_CONNECT_CLOSED: state = "closed"; break;
    case ANSL_CONNECT_TIMEOUT: state = "timeout"; break;
    default: state = "error"; break;
    }
    if (detail[0] == '\0') (void)snprintf(detail, sizeof(detail), "%s", state);
    ansl_report_init(&report);
    if (!ansl_report_add(&report, "state", state) ||
        !ansl_report_addf(&report, "host", "%.*s", (int)host_length, host) ||
        !ansl_report_add_whole(&report, "port", (int64_t)port) ||
        !ansl_report_add(&report, "address", address) ||
        !ansl_report_add_whole(&report, "elapsed_ms", (int64_t)elapsed) ||
        !ansl_report_add(&report, "detail", detail)) {
        ansl_report_free(&report);
        return ansl_error(error, error_size,
                          "out of memory building the TCP report");
    }
    return ansl_report_finish(&report, result, error, error_size);
}

bool ansl_invoke_tcp_check(const AphelionValue *arguments,
                           size_t argument_count, AphelionValue *result,
                           char *error, size_t error_size) {
    int port;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    return tcp_check_report(arguments, 0u, port, ANSL_DEFAULT_TCP_TIMEOUT_MS,
                            result, error, error_size);
}

bool ansl_invoke_tcp_check_timeout(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size) {
    int port;
    int timeout;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_timeout_arg(&arguments[2], &timeout, error, error_size))
        return false;
    return tcp_check_report(arguments, 0u, port, timeout, result, error,
                            error_size);
}
