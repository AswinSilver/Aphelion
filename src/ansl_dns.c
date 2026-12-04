#include "ansl_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <pthread.h>
#endif

/* ------------------------------------------------------------------------- */
/* A tiny portable thread + condition-variable wrapper.                      */
/*                                                                           */
/* getaddrinfo()/getnameinfo() have no portable timeout argument.  Running   */
/* them in a detached worker lets ANSL enforce its own deadline without       */
/* changing the process-wide resolver configuration.  The request is         */
/* reference counted so a timed-out caller can return while the worker still */
/* owns its result and eventually releases it.                               */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
typedef struct AnslDnsLock {
    CRITICAL_SECTION mutex;
    CONDITION_VARIABLE condition;
} AnslDnsLock;
typedef HANDLE AnslDnsThread;
#else
typedef struct AnslDnsLock {
    pthread_mutex_t mutex;
    pthread_cond_t condition;
} AnslDnsLock;
typedef pthread_t AnslDnsThread;
#endif

typedef struct AnslDnsRequest {
    AnslDnsLock lock;
    int references;
    int done;
    int abandoned;
    int reverse;
    int family;
    int status;
    struct addrinfo *result;
    struct sockaddr_storage address;
    socklen_t address_length;
    char host[ANSL_MAX_HOST + 1u];
    char name[ANSL_MAX_REVERSE_NAME];
} AnslDnsRequest;

static void dns_lock_init(AnslDnsLock *lock) {
#ifdef _WIN32
    InitializeCriticalSection(&lock->mutex);
    InitializeConditionVariable(&lock->condition);
#else
    (void)pthread_mutex_init(&lock->mutex, NULL);
    (void)pthread_cond_init(&lock->condition, NULL);
#endif
}

static void dns_lock_destroy(AnslDnsLock *lock) {
#ifdef _WIN32
    DeleteCriticalSection(&lock->mutex);
#else
    (void)pthread_mutex_destroy(&lock->mutex);
    (void)pthread_cond_destroy(&lock->condition);
#endif
}

static void dns_lock_acquire(AnslDnsLock *lock) {
#ifdef _WIN32
    EnterCriticalSection(&lock->mutex);
#else
    (void)pthread_mutex_lock(&lock->mutex);
#endif
}

static void dns_lock_release(AnslDnsLock *lock) {
#ifdef _WIN32
    LeaveCriticalSection(&lock->mutex);
#else
    (void)pthread_mutex_unlock(&lock->mutex);
#endif
}

static void dns_condition_signal(AnslDnsLock *lock) {
#ifdef _WIN32
    WakeConditionVariable(&lock->condition);
#else
    (void)pthread_cond_signal(&lock->condition);
#endif
}

/* The POSIX condition variable uses CLOCK_REALTIME, so its deadline must be
 * expressed on the same clock rather than on the monotonic runtime clock. */
static uint64_t dns_clock_ms(void) {
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) return 0u;
    return (uint64_t)now.tv_sec * 1000u +
           (uint64_t)(now.tv_nsec / 1000000);
#endif
}

static bool dns_condition_wait_until(AnslDnsLock *lock, uint64_t deadline_ms) {
#ifdef _WIN32
    uint64_t now = (uint64_t)GetTickCount64();
    DWORD remaining;
    if (now >= deadline_ms) return false;
    remaining = (DWORD)(deadline_ms - now);
    return SleepConditionVariableCS(&lock->condition, &lock->mutex,
                                    remaining) != 0;
#else
    struct timespec timeout;
    uint64_t now;
    uint64_t remaining;
    if (clock_gettime(CLOCK_REALTIME, &timeout) != 0) return false;
    now = (uint64_t)timeout.tv_sec * 1000u +
          (uint64_t)(timeout.tv_nsec / 1000000);
    if (now >= deadline_ms) return false;
    remaining = deadline_ms - now;
    timeout.tv_sec += (time_t)(remaining / 1000u);
    timeout.tv_nsec += (long)((remaining % 1000u) * 1000000u);
    if (timeout.tv_nsec >= 1000000000L) {
        timeout.tv_sec += 1;
        timeout.tv_nsec -= 1000000000L;
    }
    return pthread_cond_timedwait(&lock->condition, &lock->mutex,
                                  &timeout) == 0;
#endif
}

static void dns_request_release(AnslDnsRequest *request) {
    bool destroy;
    dns_lock_acquire(&request->lock);
    destroy = --request->references == 0;
    dns_lock_release(&request->lock);
    if (destroy) {
        dns_lock_destroy(&request->lock);
        free(request);
    }
}

#ifdef _WIN32
static DWORD WINAPI dns_worker(LPVOID opaque)
#else
static void *dns_worker(void *opaque)
#endif
{
    AnslDnsRequest *request = (AnslDnsRequest *)opaque;
    int status;
    if (request->reverse) {
        status = getnameinfo((const struct sockaddr *)&request->address,
                             request->address_length, request->name,
                             (socklen_t)sizeof(request->name), NULL, 0,
                             NI_NAMEREQD);
    } else {
        struct addrinfo hints;
        struct addrinfo *result = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = request->family;
        hints.ai_socktype = SOCK_STREAM;
        status = getaddrinfo(request->host, NULL, &hints, &result);
        dns_lock_acquire(&request->lock);
        if (request->abandoned) {
            dns_lock_release(&request->lock);
            if (result != NULL) freeaddrinfo(result);
            dns_request_release(request);
#ifdef _WIN32
            return 0u;
#else
            return NULL;
#endif
        }
        request->status = status;
        request->result = result;
        request->done = 1;
        dns_condition_signal(&request->lock);
        dns_lock_release(&request->lock);
        dns_request_release(request);
#ifdef _WIN32
        return 0u;
#else
        return NULL;
#endif
    }
    dns_lock_acquire(&request->lock);
    if (request->abandoned) {
        dns_lock_release(&request->lock);
        dns_request_release(request);
#ifdef _WIN32
        return 0u;
#else
        return NULL;
#endif
    }
    request->status = status;
    request->done = 1;
    dns_condition_signal(&request->lock);
    dns_lock_release(&request->lock);
    dns_request_release(request);
#ifdef _WIN32
    return 0u;
#else
    return NULL;
#endif
}

static bool dns_thread_start(AnslDnsThread *thread, AnslDnsRequest *request) {
#ifdef _WIN32
    *thread = CreateThread(NULL, 0u, dns_worker, request, 0u, NULL);
    return *thread != NULL;
#else
    return pthread_create(thread, NULL, dns_worker, request) == 0;
#endif
}

static void dns_thread_detach(AnslDnsThread thread) {
#ifdef _WIN32
    if (thread != NULL) CloseHandle(thread);
#else
    (void)pthread_detach(thread);
#endif
}

static AnslDnsRequest *dns_request_create(int reverse, int family) {
    AnslDnsRequest *request =
        (AnslDnsRequest *)calloc(1u, sizeof(*request));
    if (request == NULL) return NULL;
    dns_lock_init(&request->lock);
    request->references = 2; /* caller and worker */
    request->reverse = reverse;
    request->family = family;
    return request;
}

static bool dns_request_start(AnslDnsRequest *request, char *error,
                              size_t error_size) {
    AnslDnsThread thread;
    if (!dns_thread_start(&thread, request)) {
        dns_lock_acquire(&request->lock);
        request->references = 1;
        dns_lock_release(&request->lock);
        dns_request_release(request);
        return ansl_error(error, error_size,
                          "could not start the DNS resolver worker");
    }
    dns_thread_detach(thread);
    return true;
}

static bool dns_request_wait(AnslDnsRequest *request, int timeout_ms,
                             int *status, struct addrinfo **result,
                             char *name, size_t name_size, char *error,
                             size_t error_size) {
    uint64_t deadline = dns_clock_ms() + (uint64_t)timeout_ms;
    dns_lock_acquire(&request->lock);
    while (!request->done) {
        if (!dns_condition_wait_until(&request->lock, deadline)) {
            if (!request->done) {
                request->abandoned = 1;
                dns_lock_release(&request->lock);
                dns_request_release(request);
                return ansl_error(error, error_size,
                                  "DNS resolution timed out after %d milliseconds",
                                  timeout_ms);
            }
            break;
        }
    }
    *status = request->status;
    if (result != NULL) {
        *result = request->result;
        request->result = NULL;
    }
    if (name != NULL && name_size != 0u) {
        (void)snprintf(name, name_size, "%s", request->name);
    }
    dns_lock_release(&request->lock);
    dns_request_release(request);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Lookup and reverse lookup                                                 */
/* ------------------------------------------------------------------------- */

static bool literal_address(const char *host, size_t length, int family,
                            bool *matched, char ***addresses, size_t *count,
                            char *error, size_t error_size) {
    AnslIp ip;
    char text[64];
    char **items;
    *matched = false;
    if (!ansl_ip_parse(host, length, &ip)) return true;
    *matched = true;
    if ((family == AF_INET && ip.version != 4) ||
        (family == AF_INET6 && ip.version != 6)) {
        return ansl_error(error, error_size,
                          "the supplied literal has no matching address family");
    }
    if (!ansl_ip_format(&ip, text, sizeof(text))) {
        return ansl_error(error, error_size,
                          "could not format the literal IP address");
    }
    items = (char **)malloc(sizeof(*items));
    if (items == NULL) {
        return ansl_error(error, error_size,
                          "out of memory creating the address list");
    }
    items[0] = ansl_strdup(text, strlen(text));
    if (items[0] == NULL) {
        free(items);
        return ansl_error(error, error_size,
                          "out of memory creating the address list");
    }
    *addresses = items;
    *count = 1u;
    return true;
}

bool ansl_dns_lookup(const char *host, size_t length, int family,
                     int timeout_ms, char ***addresses, size_t *count,
                     char *error, size_t error_size) {
    char normalized[ANSL_MAX_HOST + 1u];
    size_t normalized_length;
    AnslDnsRequest *request;
    struct addrinfo *result = NULL;
    struct addrinfo *entry;
    char **items;
    size_t used = 0u;
    int status = 0;
    bool literal = false;
    if (addresses == NULL || count == NULL) {
        return ansl_error(error, error_size, "DNS result storage is missing");
    }
    *addresses = NULL;
    *count = 0u;
    if (!ansl_net_init(error, error_size)) return false;
    if (timeout_ms < ANSL_MIN_TIMEOUT_MS || timeout_ms > ANSL_MAX_TIMEOUT_MS) {
        return ansl_error(error, error_size,
                          "DNS timeout is outside the supported range");
    }
    if (!ansl_host_validate(host, length, true, error, error_size))
        return false;
    normalized_length = length;
    if (normalized_length != 0u && host[normalized_length - 1u] == '.')
        --normalized_length;
    if (normalized_length == 0u ||
        normalized_length >= sizeof(normalized)) {
        return ansl_error(error, error_size, "host is invalid");
    }
    memcpy(normalized, host, normalized_length);
    normalized[normalized_length] = '\0';
    if (!literal_address(normalized, normalized_length, family, &literal,
                         addresses, count, error, error_size)) {
        return false;
    }
    if (literal) return true;
    request = dns_request_create(0, family);
    if (request == NULL) {
        return ansl_error(error, error_size,
                          "out of memory creating the DNS request");
    }
    memcpy(request->host, normalized, normalized_length + 1u);
    if (!dns_request_start(request, error, error_size)) return false;
    if (!dns_request_wait(request, timeout_ms, &status, &result, NULL, 0u,
                          error, error_size)) {
        return false;
    }
    if (status != 0) {
        if (result != NULL) freeaddrinfo(result);
        return ansl_error(error, error_size, "DNS resolution failed: %s",
                          gai_strerror(status));
    }
    items = (char **)calloc(ANSL_MAX_ADDRESSES, sizeof(*items));
    if (items == NULL) {
        if (result != NULL) freeaddrinfo(result);
        return ansl_error(error, error_size,
                          "out of memory creating the address list");
    }
    for (entry = result; entry != NULL; entry = entry->ai_next) {
        char text[INET6_ADDRSTRLEN + 1u];
        const void *source = NULL;
        int source_family = entry->ai_family;
        size_t i;
        bool duplicate = false;
        if (used >= ANSL_MAX_ADDRESSES) break;
        if (entry->ai_family == AF_INET && entry->ai_addr != NULL) {
            source = &((const struct sockaddr_in *)entry->ai_addr)->sin_addr;
        } else if (entry->ai_family == AF_INET6 && entry->ai_addr != NULL) {
            source = &((const struct sockaddr_in6 *)entry->ai_addr)->sin6_addr;
        } else {
            continue;
        }
        if (inet_ntop(source_family, source, text, sizeof(text)) == NULL)
            continue;
        for (i = 0u; i < used; ++i) {
            if (strcmp(items[i], text) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        items[used] = ansl_strdup(text, strlen(text));
        if (items[used] == NULL) {
            size_t j;
            for (j = 0u; j < used; ++j) free(items[j]);
            free(items);
            if (result != NULL) freeaddrinfo(result);
            return ansl_error(error, error_size,
                              "out of memory creating the address list");
        }
        ++used;
    }
    if (result != NULL) freeaddrinfo(result);
    if (used == 0u) {
        free(items);
        return ansl_error(error, error_size,
                          "DNS resolution returned no usable addresses");
    }
    *addresses = items;
    *count = used;
    return true;
}

bool ansl_dns_reverse(const char *ip, size_t length, int timeout_ms,
                      char *name, size_t name_size,
                      char *error, size_t error_size) {
    AnslIp address;
    struct sockaddr_storage storage;
    socklen_t storage_length;
    AnslDnsRequest *request;
    int status = 0;
    if (name == NULL || name_size == 0u) {
        return ansl_error(error, error_size, "reverse DNS result storage is missing");
    }
    name[0] = '\0';
    if (!ansl_net_init(error, error_size)) return false;
    if (timeout_ms < ANSL_MIN_TIMEOUT_MS || timeout_ms > ANSL_MAX_TIMEOUT_MS) {
        return ansl_error(error, error_size,
                          "DNS timeout is outside the supported range");
    }
    if (!ansl_ip_parse(ip, length, &address)) {
        return ansl_error(error, error_size,
                          "reverse expects a valid IP address");
    }
    if (!ansl_ip_to_sockaddr(&address, 0, &storage, &storage_length)) {
        return ansl_error(error, error_size,
                          "could not prepare the reverse lookup address");
    }
    request = dns_request_create(1, AF_UNSPEC);
    if (request == NULL) {
        return ansl_error(error, error_size,
                          "out of memory creating the DNS request");
    }
    request->address = storage;
    request->address_length = storage_length;
    if (!dns_request_start(request, error, error_size)) return false;
    if (!dns_request_wait(request, timeout_ms, &status, NULL, name, name_size,
                          error, error_size)) {
        return false;
    }
    if (status != 0) {
        return ansl_error(error, error_size, "reverse DNS lookup failed: %s",
                          gai_strerror(status));
    }
    if (name[0] == '\0') {
        return ansl_error(error, error_size,
                          "reverse DNS lookup returned no hostname");
    }
    return true;
}
