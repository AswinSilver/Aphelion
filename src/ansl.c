#include "ansl_internal.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* DNS wrappers                                                              */
/* ------------------------------------------------------------------------- */

static bool invoke_resolve(const AphelionValue *arguments, size_t argument_count,
                           AphelionValue *result, char *error, size_t error_size,
                           int family, bool with_timeout) {
    const char *host;
    size_t length;
    int timeout = family == AF_INET6 ? ANSL_DEFAULT_DNS_TIMEOUT_MS
                                     : ANSL_DEFAULT_DNS_TIMEOUT_MS;
    char **addresses = NULL;
    size_t count = 0u;
    bool ok;
    if (!ansl_text_arg(&arguments[0], &host, &length)) {
        return ansl_error(error, error_size, "DNS resolution expects a text host");
    }
    if (with_timeout &&
        !ansl_timeout_arg(&arguments[1], &timeout, error, error_size)) {
        return false;
    }
    (void)argument_count;
    if (!ansl_dns_lookup(host, length, family, timeout, &addresses, &count,
                         error, error_size)) {
        return false;
    }
    ok = ansl_make_text_list((const char *const *)addresses, count, result,
                             error, error_size);
    ansl_free_strings(addresses, count);
    return ok;
}

bool ansl_invoke_resolve(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_UNSPEC, false);
}

bool ansl_invoke_resolve_timeout(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_UNSPEC, true);
}

bool ansl_invoke_resolve_ipv4(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_INET, false);
}

bool ansl_invoke_resolve_ipv4_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_INET, true);
}

bool ansl_invoke_resolve_ipv6(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_INET6, false);
}

bool ansl_invoke_resolve_ipv6_timeout(const AphelionValue *arguments,
                                      size_t argument_count,
                                      AphelionValue *result, char *error,
                                      size_t error_size) {
    return invoke_resolve(arguments, argument_count, result, error, error_size,
                          AF_INET6, true);
}

static bool invoke_reverse(const AphelionValue *arguments,
                           size_t argument_count, AphelionValue *result,
                           char *error, size_t error_size, bool with_timeout) {
    const char *ip;
    size_t length;
    int timeout = ANSL_DEFAULT_DNS_TIMEOUT_MS;
    char name[1025];
    if (!ansl_text_arg(&arguments[0], &ip, &length)) {
        return ansl_error(error, error_size,
                          "reverse DNS expects a text IP address");
    }
    if (with_timeout &&
        !ansl_timeout_arg(&arguments[1], &timeout, error, error_size)) {
        return false;
    }
    (void)argument_count;
    if (!ansl_dns_reverse(ip, length, timeout, name, sizeof(name), error,
                          error_size)) {
        return false;
    }
    return ansl_make_text(name, strlen(name), result, error, error_size);
}

bool ansl_invoke_reverse(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size) {
    return invoke_reverse(arguments, argument_count, result, error, error_size,
                          false);
}

bool ansl_invoke_reverse_timeout(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size) {
    return invoke_reverse(arguments, argument_count, result, error, error_size,
                          true);
}

/* ------------------------------------------------------------------------- */
/* Report helper                                                             */
/* ------------------------------------------------------------------------- */

bool ansl_invoke_report_field(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size) {
    const char *report;
    const char *key;
    const char *value = "";
    size_t report_length;
    size_t key_length;
    size_t value_length = 0u;
    size_t i;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &report, &report_length) ||
        !ansl_text_arg(&arguments[1], &key, &key_length)) {
        return ansl_error(error, error_size,
                          "report_field expects two text arguments");
    }
    if (key_length == 0u) {
        return ansl_error(error, error_size,
                          "report_field key must not be empty");
    }
    for (i = 0u; i < key_length; ++i) {
        if (key[i] == '=' || key[i] == '\n' || key[i] == '\r') {
            return ansl_error(error, error_size,
                              "report_field key contains an invalid character");
        }
    }
    if (ansl_report_get(report, report_length, key, key_length, &value,
                        &value_length)) {
        return ansl_make_text(value, value_length, result, error, error_size);
    }
    return ansl_make_text("", 0u, result, error, error_size);
}

/* ------------------------------------------------------------------------- */
/* Registry                                                                  */
/* ------------------------------------------------------------------------- */

#define ANSL_TEXT_PARAM APHELION_NATIVE_PARAM_TEXT
#define ANSL_WHOLE_PARAM APHELION_NATIVE_PARAM_WHOLE

static const AphelionNativeFunction ansl_functions[] = {
    {"ansl", "is_ipv4", "is_ipv4(text) -> signal", 1u,
     {ANSL_TEXT_PARAM}, TYPE_SIGNAL, ansl_invoke_is_ipv4},
    {"ansl", "is_ipv6", "is_ipv6(text) -> signal", 1u,
     {ANSL_TEXT_PARAM}, TYPE_SIGNAL, ansl_invoke_is_ipv6},
    {"ansl", "is_ip", "is_ip(text) -> signal", 1u,
     {ANSL_TEXT_PARAM}, TYPE_SIGNAL, ansl_invoke_is_ip},
    {"ansl", "is_private_ip", "is_private_ip(text) -> signal", 1u,
     {ANSL_TEXT_PARAM}, TYPE_SIGNAL, ansl_invoke_is_private_ip},
    {"ansl", "ip_version", "ip_version(text) -> whole", 1u,
     {ANSL_TEXT_PARAM}, TYPE_WHOLE, ansl_invoke_ip_version},
    {"ansl", "ip_class", "ip_class(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_ip_class},
    {"ansl", "normalize_ip", "normalize_ip(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_normalize_ip},
    {"ansl", "cidr_info", "cidr_info(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_cidr_info},
    {"ansl", "network_address", "network_address(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_network_address},
    {"ansl", "broadcast_address", "broadcast_address(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_broadcast_address},
    {"ansl", "subnet_mask", "subnet_mask(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_subnet_mask},
    {"ansl", "ip_in_range", "ip_in_range(text, text) -> signal", 2u,
     {ANSL_TEXT_PARAM, ANSL_TEXT_PARAM}, TYPE_SIGNAL,
     ansl_invoke_ip_in_range},

    {"ansl", "resolve", "resolve(text) -> [text]", 1u,
     {ANSL_TEXT_PARAM}, TYPE_LIST_TEXT, ansl_invoke_resolve},
    {"ansl", "resolve_with_timeout",
     "resolve_with_timeout(text, whole) -> [text]", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_LIST_TEXT,
     ansl_invoke_resolve_timeout},
    {"ansl", "resolve_ipv4", "resolve_ipv4(text) -> [text]", 1u,
     {ANSL_TEXT_PARAM}, TYPE_LIST_TEXT, ansl_invoke_resolve_ipv4},
    {"ansl", "resolve_ipv4_with_timeout",
     "resolve_ipv4_with_timeout(text, whole) -> [text]", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_LIST_TEXT,
     ansl_invoke_resolve_ipv4_timeout},
    {"ansl", "resolve_ipv6", "resolve_ipv6(text) -> [text]", 1u,
     {ANSL_TEXT_PARAM}, TYPE_LIST_TEXT, ansl_invoke_resolve_ipv6},
    {"ansl", "resolve_ipv6_with_timeout",
     "resolve_ipv6_with_timeout(text, whole) -> [text]", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_LIST_TEXT,
     ansl_invoke_resolve_ipv6_timeout},
    {"ansl", "reverse", "reverse(text) -> text", 1u,
     {ANSL_TEXT_PARAM}, TYPE_TEXT, ansl_invoke_reverse},
    {"ansl", "reverse_with_timeout", "reverse_with_timeout(text, whole) -> text",
     2u, {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_reverse_timeout},

    {"ansl", "tcp_check", "tcp_check(text, whole) -> text", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT, ansl_invoke_tcp_check},
    {"ansl", "tcp_check_with_timeout",
     "tcp_check_with_timeout(text, whole, whole) -> text", 3u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_tcp_check_timeout},

    {"ansl", "tls_inspect", "tls_inspect(text, whole) -> text", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT, ansl_invoke_tls_inspect},
    {"ansl", "tls_inspect_with_timeout",
     "tls_inspect_with_timeout(text, whole, whole) -> text", 3u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_tls_inspect_timeout},
    {"ansl", "tls_verify", "tls_verify(text, whole) -> signal", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_SIGNAL,
     ansl_invoke_tls_verify},
    {"ansl", "tls_verify_with_timeout",
     "tls_verify_with_timeout(text, whole, whole) -> signal", 3u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_WHOLE_PARAM}, TYPE_SIGNAL,
     ansl_invoke_tls_verify_timeout},
    {"ansl", "tls_certificate_pem", "tls_certificate_pem(text, whole) -> text",
     2u, {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_tls_certificate_pem},
    {"ansl", "tls_certificate_pem_with_timeout",
     "tls_certificate_pem_with_timeout(text, whole, whole) -> text", 3u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_tls_certificate_pem_timeout},

    {"ansl", "http_inspect", "http_inspect(text, whole) -> text", 2u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT, ansl_invoke_http_inspect},
    {"ansl", "http_inspect_with_timeout",
     "http_inspect_with_timeout(text, whole, whole) -> text", 3u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_WHOLE_PARAM}, TYPE_TEXT,
     ansl_invoke_http_inspect_timeout},
    {"ansl", "http_inspect_path", "http_inspect_path(text, whole, text) -> text",
     3u, {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_TEXT_PARAM}, TYPE_TEXT,
     ansl_invoke_http_inspect_path},
    {"ansl", "http_inspect_path_with_timeout",
     "http_inspect_path_with_timeout(text, whole, text, whole) -> text", 4u,
     {ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM, ANSL_TEXT_PARAM, ANSL_WHOLE_PARAM},
     TYPE_TEXT, ansl_invoke_http_inspect_path_timeout},

    {"ansl", "report_field", "report_field(text, text) -> text", 2u,
     {ANSL_TEXT_PARAM, ANSL_TEXT_PARAM}, TYPE_TEXT,
     ansl_invoke_report_field}
};

const AphelionNativeFunction *aphelion_ansl_function_table(unsigned *count) {
    if (count != NULL) {
        *count = (unsigned)(sizeof(ansl_functions) / sizeof(ansl_functions[0]));
    }
    return ansl_functions;
}
