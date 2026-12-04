#include "ansl_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

bool ansl_error(char *error, size_t error_size, const char *format, ...) {
    va_list arguments;
    if (error != NULL && error_size != 0u) {
        va_start(arguments, format);
        (void)vsnprintf(error, error_size, format, arguments);
        va_end(arguments);
    }
    return false;
}

bool ansl_text_arg(const AphelionValue *value, const char **data, size_t *length) {
    if (value == NULL || value->type != APHELION_VALUE_TEXT ||
        value->as.text == NULL) {
        return false;
    }
    *data = value->as.text->bytes;
    *length = value->as.text->length;
    return true;
}

bool ansl_whole_arg(const AphelionValue *value, int64_t *number) {
    if (value == NULL || value->type != APHELION_VALUE_WHOLE) {
        return false;
    }
    *number = value->as.whole;
    return true;
}

bool ansl_make_text(const char *data, size_t length, AphelionValue *result,
                    char *error, size_t error_size) {
    *result = aphelion_value_text_n(data != NULL ? data : "", length);
    if (result->type != APHELION_VALUE_TEXT) {
        return ansl_error(error, error_size,
                          "out of memory creating native text result");
    }
    return true;
}

bool ansl_make_signal(bool value, AphelionValue *result) {
    *result = aphelion_value_signal(value);
    return true;
}

bool ansl_make_text_list(const char *const *items, size_t count,
                         AphelionValue *result, char *error,
                         size_t error_size) {
    AphelionValue *values = NULL;
    size_t i;
    if (count != 0u) {
        if (items == NULL || count > (SIZE_MAX / sizeof(*values))) {
            return ansl_error(error, error_size, "address list is too large");
        }
        values = (AphelionValue *)malloc(count * sizeof(*values));
        if (values == NULL) {
            return ansl_error(error, error_size,
                              "out of memory creating address list");
        }
    }
    for (i = 0u; i < count; ++i) {
        values[i] = aphelion_value_text(items[i] != NULL ? items[i] : "");
        if (values[i].type != APHELION_VALUE_TEXT) {
            size_t j;
            for (j = 0u; j < i; ++j) aphelion_value_destroy(&values[j]);
            free(values);
            return ansl_error(error, error_size,
                              "out of memory creating address list");
        }
    }
    *result = aphelion_value_list(APHELION_VALUE_TEXT, values, count);
    for (i = 0u; i < count; ++i) aphelion_value_destroy(&values[i]);
    free(values);
    if (result->type != APHELION_VALUE_LIST) {
        return ansl_error(error, error_size,
                          "out of memory creating address list");
    }
    return true;
}

bool ansl_timeout_arg(const AphelionValue *value, int *timeout_ms,
                      char *error, size_t error_size) {
    int64_t number;
    if (!ansl_whole_arg(value, &number)) {
        return ansl_error(error, error_size,
                          "timeout must be a whole number of milliseconds");
    }
    if (number < ANSL_MIN_TIMEOUT_MS || number > ANSL_MAX_TIMEOUT_MS) {
        return ansl_error(error, error_size,
                          "timeout must be between %d and %d milliseconds",
                          ANSL_MIN_TIMEOUT_MS, ANSL_MAX_TIMEOUT_MS);
    }
    *timeout_ms = (int)number;
    return true;
}

bool ansl_port_arg(const AphelionValue *value, int *port,
                   char *error, size_t error_size) {
    int64_t number;
    if (!ansl_whole_arg(value, &number)) {
        return ansl_error(error, error_size, "port must be a whole number");
    }
    if (number < 1 || number > 65535) {
        return ansl_error(error, error_size,
                          "port must be between 1 and 65535");
    }
    *port = (int)number;
    return true;
}

char *ansl_strdup(const char *text, size_t length) {
    char *copy;
    if (text == NULL || length > SIZE_MAX - 1u) return NULL;
    copy = (char *)malloc(length + 1u);
    if (copy == NULL) return NULL;
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

void ansl_free_strings(char **items, size_t count) {
    size_t i;
    if (items == NULL) return;
    for (i = 0u; i < count; ++i) free(items[i]);
    free(items);
}

/* ------------------------------------------------------------------------- */
/* Buffers                                                                   */
/* ------------------------------------------------------------------------- */

void ansl_buffer_init(AnslBuffer *buffer) {
    buffer->data = NULL;
    buffer->length = 0u;
    buffer->capacity = 0u;
}

void ansl_buffer_free(AnslBuffer *buffer) {
    if (buffer == NULL) return;
    free(buffer->data);
    buffer->data = NULL;
    buffer->length = 0u;
    buffer->capacity = 0u;
}

static bool buffer_reserve(AnslBuffer *buffer, size_t extra) {
    size_t needed;
    size_t capacity;
    char *grown;
    if (extra > SIZE_MAX - buffer->length - 1u) return false;
    needed = buffer->length + extra + 1u;
    if (needed <= buffer->capacity) return true;
    capacity = buffer->capacity != 0u ? buffer->capacity : 128u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) {
            capacity = needed;
            break;
        }
        capacity *= 2u;
    }
    grown = (char *)realloc(buffer->data, capacity);
    if (grown == NULL) return false;
    buffer->data = grown;
    buffer->capacity = capacity;
    return true;
}

bool ansl_buffer_append(AnslBuffer *buffer, const char *data, size_t length) {
    if (buffer == NULL || (data == NULL && length != 0u)) return false;
    if (!buffer_reserve(buffer, length)) return false;
    if (length != 0u) memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return true;
}

bool ansl_buffer_append_cstr(AnslBuffer *buffer, const char *text) {
    return ansl_buffer_append(buffer, text, text != NULL ? strlen(text) : 0u);
}

bool ansl_buffer_appendf(AnslBuffer *buffer, const char *format, ...) {
    char local[2048];
    va_list arguments;
    int written;
    va_start(arguments, format);
    written = vsnprintf(local, sizeof(local), format, arguments);
    va_end(arguments);
    if (written < 0) return false;
    if ((size_t)written >= sizeof(local)) written = (int)sizeof(local) - 1;
    return ansl_buffer_append(buffer, local, (size_t)written);
}

/* ------------------------------------------------------------------------- */
/* Reports                                                                   */
/* ------------------------------------------------------------------------- */

void ansl_report_init(AnslReport *report) {
    ansl_buffer_init(&report->buffer);
}

void ansl_report_free(AnslReport *report) {
    if (report == NULL) return;
    ansl_buffer_free(&report->buffer);
}

static bool report_key_valid(const char *key) {
    const char *cursor;
    if (key == NULL || key[0] == '\0') return false;
    for (cursor = key; *cursor != '\0'; ++cursor) {
        if (*cursor == '=' || *cursor == '\r' || *cursor == '\n') return false;
    }
    return true;
}

bool ansl_report_add(AnslReport *report, const char *key, const char *value) {
    char sanitized[2048];
    size_t used = 0u;
    const char *cursor;
    if (report == NULL || !report_key_valid(key)) return false;
    if (value == NULL) value = "";
    for (cursor = value; *cursor != '\0' && used + 1u < sizeof(sanitized);
         ++cursor) {
        unsigned char c = (unsigned char)*cursor;
        sanitized[used++] = (c == '\r' || c == '\n' || c == '\t' || c == '\0')
                                ? ' ' : (char)c;
    }
    sanitized[used] = '\0';
    return ansl_buffer_append_cstr(&report->buffer, key) &&
           ansl_buffer_append(&report->buffer, "=", 1u) &&
           ansl_buffer_append(&report->buffer, sanitized, used) &&
           ansl_buffer_append(&report->buffer, "\n", 1u);
}

bool ansl_report_addf(AnslReport *report, const char *key,
                      const char *format, ...) {
    char local[2048];
    va_list arguments;
    int written;
    va_start(arguments, format);
    written = vsnprintf(local, sizeof(local), format, arguments);
    va_end(arguments);
    if (written < 0) return false;
    if ((size_t)written >= sizeof(local)) written = (int)sizeof(local) - 1;
    local[written] = '\0';
    return ansl_report_add(report, key, local);
}

bool ansl_report_add_whole(AnslReport *report, const char *key, int64_t value) {
    return ansl_report_addf(report, key, "%lld", (long long)value);
}

bool ansl_report_finish(AnslReport *report, AphelionValue *result,
                        char *error, size_t error_size) {
    bool ok;
    if (report->buffer.data == NULL) {
        ok = ansl_make_text("", 0u, result, error, error_size);
    } else {
        ok = ansl_make_text(report->buffer.data, report->buffer.length,
                            result, error, error_size);
    }
    ansl_report_free(report);
    return ok;
}

bool ansl_report_get(const char *report, size_t report_length,
                     const char *key, size_t key_length,
                     const char **value, size_t *value_length) {
    size_t offset = 0u;
    if (report == NULL || key == NULL || key_length == 0u ||
        memchr(key, '=', key_length) != NULL ||
        memchr(key, '\n', key_length) != NULL ||
        memchr(key, '\r', key_length) != NULL) {
        return false;
    }
    while (offset < report_length) {
        size_t line_end = offset;
        size_t equals;
        while (line_end < report_length && report[line_end] != '\n') ++line_end;
        if (line_end - offset > key_length && report[offset + key_length] == '=' &&
            memcmp(report + offset, key, key_length) == 0) {
            equals = offset + key_length + 1u;
            if (value != NULL) *value = report + equals;
            if (value_length != NULL) *value_length = line_end - equals;
            return true;
        }
        offset = line_end < report_length ? line_end + 1u : line_end;
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Time and sockets                                                          */
/* ------------------------------------------------------------------------- */

uint64_t ansl_now_ms(void) {
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0u;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)(now.tv_nsec / 1000000);
#endif
}

static int last_socket_error(void) {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

static bool socket_error_would_block(int code) {
#ifdef _WIN32
    return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS ||
           code == WSAEALREADY;
#else
    return code == EINPROGRESS || code == EWOULDBLOCK || code == EAGAIN ||
           code == EALREADY;
#endif
}

static bool socket_error_interrupted(int code) {
#ifdef _WIN32
    return code == WSAEINTR;
#else
    return code == EINTR;
#endif
}

static void socket_error_text(int code, char *buffer, size_t size) {
#ifdef _WIN32
    (void)snprintf(buffer, size, "socket error %d", code);
#else
    const char *text = strerror(code);
    (void)snprintf(buffer, size, "%s", text != NULL ? text : "socket error");
#endif
}

static int g_net_initialized = 0;

bool ansl_net_init(char *error, size_t error_size) {
#ifndef _WIN32
    (void)error;
    (void)error_size;
    /* A peer that resets the connection must surface as a socket error rather
     * than terminating the interpreter; OpenSSL writes without MSG_NOSIGNAL. */
    (void)signal(SIGPIPE, SIG_IGN);
#endif
    if (g_net_initialized == 1) return true;
#ifdef _WIN32
    {
        WSADATA data;
        int status = WSAStartup(MAKEWORD(2, 2), &data);
        if (status != 0) {
            return ansl_error(error, error_size,
                              "Windows socket initialization failed (%d)",
                              status);
        }
    }
#endif
    g_net_initialized = 1;
    return true;
}

void ansl_socket_close(AnslSocket socket) {
    if (socket == ANSL_INVALID_SOCKET) return;
#ifdef _WIN32
    (void)closesocket(socket);
#else
    (void)close(socket);
#endif
}

bool ansl_socket_set_nonblocking(AnslSocket socket, char *error,
                                 size_t error_size) {
#ifdef _WIN32
    u_long enabled = 1u;
    if (ioctlsocket(socket, FIONBIO, &enabled) != 0) {
        char detail[128];
        socket_error_text(WSAGetLastError(), detail, sizeof(detail));
        return ansl_error(error, error_size,
                          "could not make socket non-blocking: %s", detail);
    }
#else
    int flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0 || fcntl(socket, F_SETFL, flags | O_NONBLOCK) < 0) {
        char detail[128];
        socket_error_text(errno, detail, sizeof(detail));
        return ansl_error(error, error_size,
                          "could not make socket non-blocking: %s", detail);
    }
#endif
    return true;
}

int ansl_socket_wait(AnslSocket socket, bool writable, int timeout_ms) {
    uint64_t deadline = ansl_now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
    for (;;) {
        fd_set read_set;
        fd_set write_set;
        fd_set except_set;
        struct timeval timeout;
        uint64_t now = ansl_now_ms();
        int remaining;
        int status;
        FD_ZERO(&read_set);
        FD_ZERO(&write_set);
        FD_ZERO(&except_set);
        if (socket == ANSL_INVALID_SOCKET) return -1;
        FD_SET(socket, writable ? &write_set : &read_set);
        /* A failed non-blocking connect is reported as an exceptional
         * condition on Windows, while POSIX reports it through writefds.
         * Watching exceptfds on both platforms lets the caller read SO_ERROR
         * instead of waiting for the whole timeout. */
        FD_SET(socket, &except_set);
        remaining = now < deadline ? (int)(deadline - now) : 0;
        timeout.tv_sec = remaining / 1000;
        timeout.tv_usec = (remaining % 1000) * 1000;
#ifdef _WIN32
        status = select(0, writable ? NULL : &read_set,
                        writable ? &write_set : NULL, &except_set, &timeout);
#else
        status = select(socket + 1, writable ? NULL : &read_set,
                        writable ? &write_set : NULL, &except_set, &timeout);
#endif
        if (status > 0) return 1;
        if (status == 0) return 0;
        if (!socket_error_interrupted(last_socket_error())) return -1;
    }
}

bool ansl_socket_send_all(AnslSocket socket, const char *data, size_t length,
                          uint64_t deadline_ms, char *error,
                          size_t error_size) {
    size_t sent = 0u;
    while (sent < length) {
        size_t chunk = length - sent;
        int status;
        if (chunk > 16384u) chunk = 16384u;
#ifdef _WIN32
        status = send(socket, data + sent, (int)chunk, 0);
#else
        {
            ssize_t result = send(socket, data + sent, chunk, MSG_NOSIGNAL);
            status = result > INT32_MAX ? INT32_MAX : (int)result;
        }
#endif
        if (status > 0) {
            sent += (size_t)status;
            continue;
        }
        {
            int code = last_socket_error();
            if (socket_error_would_block(code) || socket_error_interrupted(code)) {
                uint64_t now = ansl_now_ms();
                int remaining;
                int ready;
                if (now >= deadline_ms) {
                    return ansl_error(error, error_size,
                                      "network write timed out");
                }
                remaining = (int)(deadline_ms - now);
                ready = ansl_socket_wait(socket, true, remaining);
                if (ready == 1) continue;
                if (ready == 0) {
                    return ansl_error(error, error_size,
                                      "network write timed out");
                }
                return ansl_error(error, error_size,
                                  "network write failed while waiting");
            }
            {
                char detail[128];
                socket_error_text(code, detail, sizeof(detail));
                return ansl_error(error, error_size,
                                  "network write failed: %s", detail);
            }
        }
    }
    return true;
}

long ansl_socket_recv(AnslSocket socket, char *buffer, size_t capacity,
                      uint64_t deadline_ms, char *error, size_t error_size) {
    for (;;) {
        uint64_t now;
        int remaining;
        int ready;
        int status;
        if (capacity == 0u) return 0;
        now = ansl_now_ms();
        if (now >= deadline_ms) {
            (void)ansl_error(error, error_size, "network read timed out");
            return -2;
        }
        remaining = (int)(deadline_ms - now);
        ready = ansl_socket_wait(socket, false, remaining);
        if (ready == 0) return -2;
        if (ready < 0) {
            (void)ansl_error(error, error_size,
                             "network read failed while waiting");
            return -1;
        }
#ifdef _WIN32
        status = recv(socket, buffer, (int)capacity, 0);
#else
        {
            ssize_t result = recv(socket, buffer, capacity, 0);
            status = result > INT32_MAX ? INT32_MAX : (int)result;
        }
#endif
        if (status > 0) return (long)status;
        if (status == 0) return 0;
        {
            int code = last_socket_error();
            if (socket_error_would_block(code) || socket_error_interrupted(code))
                continue;
            {
                char detail[128];
                socket_error_text(code, detail, sizeof(detail));
                (void)ansl_error(error, error_size, "network read failed: %s",
                                 detail);
                return -1;
            }
        }
    }
}
