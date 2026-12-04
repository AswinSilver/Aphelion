#include "ansl_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Parsing helpers                                                           */
/* ------------------------------------------------------------------------- */

static unsigned char ascii_lower(unsigned char c) {
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c - 'A' + 'a') : c;
}

static bool text_equals_ci(const char *text, size_t length,
                           const char *literal) {
    size_t index;
    size_t literal_length = strlen(literal);
    if (length != literal_length) return false;
    for (index = 0u; index < length; ++index) {
        if (ascii_lower((unsigned char)text[index]) !=
            ascii_lower((unsigned char)literal[index])) {
            return false;
        }
    }
    return true;
}

static void trim_range(const char **start, size_t *length) {
    while (*length != 0u &&
           ((*start)[0] == ' ' || (*start)[0] == '\t')) {
        ++*start;
        --*length;
    }
    while (*length != 0u &&
           ((*start)[*length - 1u] == ' ' || (*start)[*length - 1u] == '\t' ||
            (*start)[*length - 1u] == '\r')) {
        --*length;
    }
}

static char *next_line(char **cursor) {
    char *start = *cursor;
    char *end;
    if (start == NULL) return NULL;
    end = strstr(start, "\r\n");
    if (end != NULL) {
        *end = '\0';
        *cursor = end + 2;
        return start;
    }
    end = strchr(start, '\n');
    if (end != NULL) {
        *end = '\0';
        *cursor = end + 1;
        return start;
    }
    *cursor = NULL;
    return start;
}

typedef struct HttpHeaders {
    int status;
    char version[16];
    const char *reason;
    size_t reason_length;
    const char *server;
    size_t server_length;
    const char *content_type;
    size_t content_type_length;
    const char *content_length;
    size_t content_length_length;
    const char *location;
    size_t location_length;
    const char *hsts;
    size_t hsts_length;
    const char *csp;
    size_t csp_length;
    const char *content_type_options;
    size_t content_type_options_length;
    const char *frame_options;
    size_t frame_options_length;
    const char *referrer_policy;
    size_t referrer_policy_length;
    const char *permissions_policy;
    size_t permissions_policy_length;
    size_t header_count;
} HttpHeaders;

static void store_header(HttpHeaders *headers, const char *name,
                         size_t name_length, const char *value,
                         size_t value_length) {
    ++headers->header_count;
    if (text_equals_ci(name, name_length, "server")) {
        headers->server = value;
        headers->server_length = value_length;
    } else if (text_equals_ci(name, name_length, "content-type")) {
        headers->content_type = value;
        headers->content_type_length = value_length;
    } else if (text_equals_ci(name, name_length, "content-length")) {
        headers->content_length = value;
        headers->content_length_length = value_length;
    } else if (text_equals_ci(name, name_length, "location")) {
        headers->location = value;
        headers->location_length = value_length;
    } else if (text_equals_ci(name, name_length,
                              "strict-transport-security")) {
        headers->hsts = value;
        headers->hsts_length = value_length;
    } else if (text_equals_ci(name, name_length, "content-security-policy")) {
        headers->csp = value;
        headers->csp_length = value_length;
    } else if (text_equals_ci(name, name_length, "x-content-type-options")) {
        headers->content_type_options = value;
        headers->content_type_options_length = value_length;
    } else if (text_equals_ci(name, name_length, "x-frame-options")) {
        headers->frame_options = value;
        headers->frame_options_length = value_length;
    } else if (text_equals_ci(name, name_length, "referrer-policy")) {
        headers->referrer_policy = value;
        headers->referrer_policy_length = value_length;
    } else if (text_equals_ci(name, name_length, "permissions-policy")) {
        headers->permissions_policy = value;
        headers->permissions_policy_length = value_length;
    }
}

static bool parse_response(char *buffer, HttpHeaders *headers,
                           char *problem, size_t problem_size) {
    char *cursor = buffer;
    char *line = next_line(&cursor);
    char *space;
    char *end;
    long status;
    memset(headers, 0, sizeof(*headers));
    if (line == NULL || line[0] == '\0') {
        (void)snprintf(problem, problem_size, "the HTTP response was empty");
        return false;
    }
    space = strchr(line, ' ');
    if (space == NULL) {
        (void)snprintf(problem, problem_size,
                       "the HTTP status line is malformed");
        return false;
    }
    *space = '\0';
    if (strlen(line) + 1u > sizeof(headers->version)) {
        (void)snprintf(problem, problem_size,
                       "the HTTP version is not recognised");
        return false;
    }
    (void)snprintf(headers->version, sizeof(headers->version), "%s", line);
    if (strncmp(headers->version, "HTTP/", 5u) != 0) {
        (void)snprintf(problem, problem_size,
                       "the HTTP status line is malformed");
        return false;
    }
    line = space + 1;
    while (*line == ' ') ++line;
    if (line[0] < '1' || line[0] > '5' || line[1] < '0' || line[1] > '9' ||
        line[2] < '0' || line[2] > '9') {
        (void)snprintf(problem, problem_size,
                       "the HTTP status code is malformed");
        return false;
    }
    status = (line[0] - '0') * 100L + (line[1] - '0') * 10L + (line[2] - '0');
    headers->status = (int)status;
    line += 3;
    if (*line == ' ') ++line;
    end = line + strlen(line);
    while (end > line && (end[-1] == ' ' || end[-1] == '\r')) --end;
    headers->reason = line;
    headers->reason_length = (size_t)(end - line);

    while ((line = next_line(&cursor)) != NULL) {
        const char *name;
        const char *value;
        size_t name_length;
        size_t value_length;
        char *colon;
        if (line[0] == '\0') break;
        colon = strchr(line, ':');
        if (colon == NULL) continue;
        *colon = '\0';
        name = line;
        name_length = strlen(line);
        value = colon + 1;
        value_length = strlen(value);
        trim_range(&value, &value_length);
        while (name_length != 0u &&
               (name[name_length - 1u] == ' ' || name[name_length - 1u] == '\t'))
            --name_length;
        store_header(headers, name, name_length, value, value_length);
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Inspection                                                                */
/* ------------------------------------------------------------------------- */

static bool header_value_is(const char *value, size_t length) {
    return value != NULL && length != 0u;
}

static bool http_inspect_request(const AphelionValue *arguments, size_t index,
                                 int port, const char *path,
                                 size_t path_length, int timeout_ms,
                                 AphelionValue *result, char *error,
                                 size_t error_size) {
    const char *host;
    size_t host_length;
    AnslSocket socket = ANSL_INVALID_SOCKET;
    char address[64];
    char detail[192];
    AnslBuffer request;
    char header_storage[ANSL_MAX_HEADER_BYTES + 1u];
    size_t used = 0u;
    size_t header_length = 0u;
    uint64_t deadline;
    AnslConnectOutcome outcome;
    HttpHeaders headers;
    char problem[160];
    bool parsed = false;
    AnslReport report;
    bool ok;

    if (!ansl_text_arg(&arguments[index], &host, &host_length)) {
        return ansl_error(error, error_size, "http_inspect expects a text host");
    }
    if (!ansl_host_validate(host, host_length, true, error, error_size)) {
        return false;
    }
    if (path_length == 0u || path[0] != '/' ||
        path_length > ANSL_MAX_URL) {
        return ansl_error(error, error_size,
                          "HTTP path must begin with '/' and be at most %u "
                          "bytes", ANSL_MAX_URL);
    }
    {
        size_t i;
        for (i = 0u; i < path_length; ++i) {
            unsigned char c = (unsigned char)path[i];
            if (c <= 0x20u || c == 0x7fu) {
                return ansl_error(error, error_size,
                                  "HTTP path contains a control or space "
                                  "character");
            }
        }
    }
    deadline = ansl_now_ms() + (uint64_t)timeout_ms;
    outcome = ansl_tcp_connect(host, host_length, port, timeout_ms, &socket,
                               address, sizeof(address), detail,
                               sizeof(detail));
    ansl_report_init(&report);
    if (outcome != ANSL_CONNECT_OPEN) {
        if (!ansl_report_add(&report, "state", "error") ||
            !ansl_report_add(&report, "error",
                             outcome == ANSL_CONNECT_TIMEOUT
                                 ? "TCP connection timed out"
                                 : (outcome == ANSL_CONNECT_CLOSED
                                        ? "TCP connection refused"
                                        : "TCP connection failed"))) {
            ansl_report_free(&report);
            return ansl_error(error, error_size,
                              "out of memory building the HTTP report");
        }
        return ansl_report_finish(&report, result, error, error_size);
    }

    ansl_buffer_init(&request);
    ok = ansl_buffer_append(&request, "GET ", 4u) &&
         ansl_buffer_append(&request, path, path_length) &&
         ansl_buffer_append(&request, " HTTP/1.1\r\nHost: ", 17u) &&
         ansl_buffer_append(&request, host, host_length);
    if (ok && port != 80) ok = ansl_buffer_appendf(&request, ":%d", port);
    ok = ok && ansl_buffer_append(
                   &request,
                   "\r\nUser-Agent: Aphelion-ANSL/0.2\r\n"
                   "Accept: */*\r\nConnection: close\r\n\r\n",
                   strlen("\r\nUser-Agent: Aphelion-ANSL/0.2\r\n"
                          "Accept: */*\r\nConnection: close\r\n\r\n"));
    if (!ok) {
        ansl_buffer_free(&request);
        ansl_socket_close(socket);
        ansl_report_free(&report);
        return ansl_error(error, error_size,
                          "out of memory building the HTTP request");
    }
    if (!ansl_socket_send_all(socket, request.data, request.length, deadline,
                              detail, sizeof(detail))) {
        ansl_buffer_free(&request);
        ansl_socket_close(socket);
        if (!ansl_report_add(&report, "state", "error") ||
            !ansl_report_add(&report, "error", detail)) {
            ansl_report_free(&report);
            return ansl_error(error, error_size,
                              "out of memory building the HTTP report");
        }
        return ansl_report_finish(&report, result, error, error_size);
    }
    ansl_buffer_free(&request);

    detail[0] = '\0';
    while (used < ANSL_MAX_HEADER_BYTES) {
        long received = ansl_socket_recv(socket, header_storage + used,
                                         ANSL_MAX_HEADER_BYTES - used,
                                         deadline, detail, sizeof(detail));
        if (received > 0) {
            used += (size_t)received;
            header_storage[used] = '\0';
            if (strstr(header_storage, "\r\n\r\n") != NULL ||
                strstr(header_storage, "\n\n") != NULL) {
                break;
            }
            continue;
        }
        if (received == 0) break;
        if (received == -2) {
            (void)snprintf(detail, sizeof(detail),
                           "HTTP response timed out");
        }
        break;
    }
    ansl_socket_close(socket);
    header_storage[used] = '\0';
    if (used == 0u) {
        if (!ansl_report_add(&report, "state", "error") ||
            !ansl_report_add(&report, "error",
                             detail[0] != '\0' ? detail
                                               : "no HTTP response was received")) {
            ansl_report_free(&report);
            return ansl_error(error, error_size,
                              "out of memory building the HTTP report");
        }
        return ansl_report_finish(&report, result, error, error_size);
    }
    {
        char *end = strstr(header_storage, "\r\n\r\n");
        if (end != NULL) {
            header_length = (size_t)(end - header_storage) + 4u;
        } else {
            end = strstr(header_storage, "\n\n");
            header_length = end != NULL ? (size_t)(end - header_storage) + 2u
                                        : used;
        }
    }
    parsed = parse_response(header_storage, &headers, problem,
                            sizeof(problem));
    if (!parsed) {
        if (!ansl_report_add(&report, "state", "error") ||
            !ansl_report_add(&report, "error", problem)) {
            ansl_report_free(&report);
            return ansl_error(error, error_size,
                              "out of memory building the HTTP report");
        }
        return ansl_report_finish(&report, result, error, error_size);
    }

    ok = ansl_report_add(&report, "state", "ok") &&
         ansl_report_add(&report, "version", headers.version) &&
         ansl_report_add_whole(&report, "status", headers.status) &&
         ansl_report_add(&report, "reason",
                         headers.reason != NULL ? headers.reason : "") &&
         ansl_report_add(&report, "server",
                         headers.server != NULL ? headers.server : "") &&
         ansl_report_add(&report, "content_type",
                         headers.content_type != NULL
                             ? headers.content_type : "") &&
         ansl_report_add(&report, "content_length",
                         headers.content_length != NULL
                             ? headers.content_length : "") &&
         ansl_report_add(&report, "location",
                         headers.location != NULL ? headers.location : "") &&
         ansl_report_add(&report, "redirect",
                         headers.status >= 300 && headers.status < 400 &&
                                 header_value_is(headers.location,
                                                 headers.location_length)
                             ? "yes"
                             : "no") &&
         ansl_report_add(&report, "strict_transport_security",
                         header_value_is(headers.hsts, headers.hsts_length)
                             ? "yes" : "no") &&
         ansl_report_add(&report, "strict_transport_security_value",
                         headers.hsts != NULL ? headers.hsts : "") &&
         ansl_report_add(&report, "content_security_policy",
                         header_value_is(headers.csp, headers.csp_length)
                             ? "yes" : "no") &&
         ansl_report_add(&report, "content_security_policy_value",
                         headers.csp != NULL ? headers.csp : "") &&
         ansl_report_add(&report, "x_content_type_options",
                         header_value_is(headers.content_type_options,
                                         headers.content_type_options_length)
                             ? "yes" : "no") &&
         ansl_report_add(&report, "x_frame_options",
                         header_value_is(headers.frame_options,
                                         headers.frame_options_length)
                             ? "yes" : "no") &&
         ansl_report_add(&report, "referrer_policy",
                         header_value_is(headers.referrer_policy,
                                         headers.referrer_policy_length)
                             ? "yes" : "no") &&
         ansl_report_add(&report, "permissions_policy",
                         header_value_is(headers.permissions_policy,
                                         headers.permissions_policy_length)
                             ? "yes" : "no") &&
         ansl_report_add_whole(&report, "headers",
                               (int64_t)headers.header_count) &&
         ansl_report_add_whole(&report, "header_bytes",
                               (int64_t)header_length);
    if (!ok) {
        ansl_report_free(&report);
        return ansl_error(error, error_size,
                          "out of memory building the HTTP report");
    }
    return ansl_report_finish(&report, result, error, error_size);
}

bool ansl_invoke_http_inspect(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size) {
    int port;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    return http_inspect_request(arguments, 0u, port, "/", 1u,
                                ANSL_DEFAULT_HTTP_TIMEOUT_MS, result, error,
                                error_size);
}

bool ansl_invoke_http_inspect_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size) {
    int port;
    int timeout;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_timeout_arg(&arguments[2], &timeout, error, error_size))
        return false;
    return http_inspect_request(arguments, 0u, port, "/", 1u, timeout, result,
                                error, error_size);
}

bool ansl_invoke_http_inspect_path(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size) {
    int port;
    const char *path;
    size_t path_length;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_text_arg(&arguments[2], &path, &path_length)) {
        return ansl_error(error, error_size,
                          "http_inspect_path expects a text path");
    }
    return http_inspect_request(arguments, 0u, port, path, path_length,
                                ANSL_DEFAULT_HTTP_TIMEOUT_MS, result, error,
                                error_size);
}

bool ansl_invoke_http_inspect_path_timeout(const AphelionValue *arguments,
                                           size_t argument_count,
                                           AphelionValue *result, char *error,
                                           size_t error_size) {
    int port;
    int timeout;
    const char *path;
    size_t path_length;
    (void)argument_count;
    if (!ansl_port_arg(&arguments[1], &port, error, error_size)) return false;
    if (!ansl_text_arg(&arguments[2], &path, &path_length)) {
        return ansl_error(error, error_size,
                          "http_inspect_path expects a text path");
    }
    if (!ansl_timeout_arg(&arguments[3], &timeout, error, error_size))
        return false;
    return http_inspect_request(arguments, 0u, port, path, path_length,
                                timeout, result, error, error_size);
}
