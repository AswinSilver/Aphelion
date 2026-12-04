#include "ansl_internal.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Parsing and formatting                                                    */
/* ------------------------------------------------------------------------- */

static bool parse_ipv4(const char *text, size_t length, unsigned char out[4]) {
    size_t index = 0u;
    size_t part = 0u;
    unsigned value = 0u;
    bool digits = false;
    if (length == 0u || length > 15u) return false;
    while (index < length) {
        unsigned char c = (unsigned char)text[index];
        if (c >= '0' && c <= '9') {
            if (!digits && c == '0' && index + 1u < length &&
                text[index + 1u] >= '0' && text[index + 1u] <= '9') {
                return false; /* reject leading zeroes such as 01 */
            }
            value = value * 10u + (unsigned)(c - '0');
            if (value > 255u) return false;
            digits = true;
        } else if (c == '.') {
            if (!digits || part >= 3u) return false;
            out[part++] = (unsigned char)value;
            value = 0u;
            digits = false;
        } else {
            return false;
        }
        ++index;
    }
    if (!digits || part != 3u) return false;
    out[3] = (unsigned char)value;
    return true;
}

bool ansl_ip_parse(const char *text, size_t length, AnslIp *ip) {
    char buffer[64];
    if (text == NULL || ip == NULL || length == 0u || length >= sizeof(buffer)) {
        return false;
    }
    if (memchr(text, '\0', length) != NULL) return false;
    if (memchr(text, '%', length) != NULL) return false; /* no zone identifiers */
    memset(ip, 0, sizeof(*ip));
    if (memchr(text, ':', length) != NULL) {
        char *error = NULL;
        (void)ansl_net_init(error, 0u);
        if (length > 45u) return false;
        memcpy(buffer, text, length);
        buffer[length] = '\0';
        if (inet_pton(AF_INET6, buffer, ip->bytes) != 1) return false;
        ip->version = 6;
        return true;
    }
    if (!parse_ipv4(text, length, ip->bytes)) return false;
    ip->version = 4;
    return true;
}

bool ansl_ip_format(const AnslIp *ip, char *buffer, size_t buffer_size) {
    if (ip == NULL || buffer == NULL || buffer_size == 0u) return false;
    if (ip->version == 4) {
        int written = snprintf(buffer, buffer_size, "%u.%u.%u.%u",
                               (unsigned)ip->bytes[0], (unsigned)ip->bytes[1],
                               (unsigned)ip->bytes[2], (unsigned)ip->bytes[3]);
        return written > 0 && (size_t)written < buffer_size;
    }
    if (ip->version == 6) {
        char *error = NULL;
        (void)ansl_net_init(error, 0u);
        return inet_ntop(AF_INET6, ip->bytes, buffer, (socklen_t)buffer_size) !=
               NULL;
    }
    return false;
}

bool ansl_ip_equal(const AnslIp *left, const AnslIp *right) {
    size_t length;
    if (left == NULL || right == NULL || left->version != right->version)
        return false;
    length = left->version == 4 ? 4u : 16u;
    return memcmp(left->bytes, right->bytes, length) == 0;
}

/* ------------------------------------------------------------------------- */
/* Classification                                                            */
/* ------------------------------------------------------------------------- */

const char *ansl_ip_class(const AnslIp *ip) {
    const unsigned char *b;
    if (ip == NULL) return "invalid";
    b = ip->bytes;
    if (ip->version == 4) {
        if (b[0] == 0u && b[1] == 0u && b[2] == 0u && b[3] == 0u)
            return "unspecified";
        if (b[0] == 0u) return "this-network";
        if (b[0] == 10u) return "private";
        if (b[0] == 172u && (b[1] & 0xf0u) == 16u) return "private";
        if (b[0] == 192u && b[1] == 168u) return "private";
        if (b[0] == 127u) return "loopback";
        if (b[0] == 169u && b[1] == 254u) return "link-local";
        if (b[0] == 100u && (b[1] & 0xc0u) == 64u) return "shared";
        if (b[0] == 192u && b[1] == 0u && b[2] == 2u) return "documentation";
        if (b[0] == 198u && b[1] == 51u && b[2] == 100u)
            return "documentation";
        if (b[0] == 203u && b[1] == 0u && b[2] == 113u)
            return "documentation";
        if (b[0] == 198u && (b[1] & 0xfeu) == 18u) return "benchmarking";
        if (b[0] >= 224u && b[0] <= 239u) return "multicast";
        if (b[0] == 255u && b[1] == 255u && b[2] == 255u && b[3] == 255u)
            return "broadcast";
        if (b[0] >= 240u) return "reserved";
        return "public";
    }
    if (ip->version == 6) {
        static const unsigned char zero[16] = {0};
        static const unsigned char loopback[16] = {
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1
        };
        if (memcmp(b, zero, 16u) == 0) return "unspecified";
        if (memcmp(b, loopback, 16u) == 0) return "loopback";
        if (b[0] == 0xfeu && (b[1] & 0xc0u) == 0x80u) return "link-local";
        if ((b[0] & 0xfeu) == 0xfcu) return "unique-local";
        if (b[0] == 0xffu) return "multicast";
        if (b[0] == 0x20u && b[1] == 0x01u && b[2] == 0x0du && b[3] == 0xb8u)
            return "documentation";
        if (b[0] == 0x20u && b[1] == 0x02u) return "6to4";
        if (b[0] == 0x20u && b[1] == 0x01u && b[2] == 0x00u && b[3] == 0x00u)
            return "teredo";
        if (memcmp(b, zero, 10u) == 0 && b[10] == 0xffu && b[11] == 0xffu)
            return "ipv4-mapped";
        return "global";
    }
    return "invalid";
}

bool ansl_ip_is_private(const AnslIp *ip) {
    const char *classification;
    if (ip == NULL) return false;
    if (ip->version == 6 && memcmp(ip->bytes, "\0\0\0\0\0\0\0\0\0\0\xff\xff",
                                   12u) == 0) {
        AnslIp mapped;
        memset(&mapped, 0, sizeof(mapped));
        mapped.version = 4;
        memcpy(mapped.bytes, ip->bytes + 12u, 4u);
        return ansl_ip_is_private(&mapped);
    }
    classification = ansl_ip_class(ip);
    return strcmp(classification, "private") == 0 ||
           strcmp(classification, "loopback") == 0 ||
           strcmp(classification, "link-local") == 0 ||
           strcmp(classification, "unique-local") == 0 ||
           strcmp(classification, "shared") == 0 ||
           strcmp(classification, "unspecified") == 0 ||
           strcmp(classification, "this-network") == 0 ||
           strcmp(classification, "documentation") == 0 ||
           strcmp(classification, "benchmarking") == 0 ||
           strcmp(classification, "reserved") == 0 ||
           strcmp(classification, "broadcast") == 0;
}

bool ansl_ip_to_sockaddr(const AnslIp *ip, int port,
                         struct sockaddr_storage *storage, socklen_t *length) {
    if (ip == NULL || storage == NULL || length == NULL) return false;
    memset(storage, 0, sizeof(*storage));
    if (ip->version == 4) {
        struct sockaddr_in *address = (struct sockaddr_in *)storage;
        address->sin_family = AF_INET;
        address->sin_port = htons((unsigned short)port);
        memcpy(&address->sin_addr, ip->bytes, 4u);
        *length = (socklen_t)sizeof(*address);
        return true;
    }
    if (ip->version == 6) {
        struct sockaddr_in6 *address = (struct sockaddr_in6 *)storage;
        address->sin6_family = AF_INET6;
        address->sin6_port = htons((unsigned short)port);
        memcpy(&address->sin6_addr, ip->bytes, 16u);
        *length = (socklen_t)sizeof(*address);
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Host validation                                                           */
/* ------------------------------------------------------------------------- */

static bool hostname_character(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_';
}

bool ansl_host_validate(const char *host, size_t length, bool allow_ip,
                        char *error, size_t error_size) {
    size_t index;
    size_t label_start = 0u;
    AnslIp parsed;
    if (host == NULL || length == 0u) {
        return ansl_error(error, error_size, "host must not be empty");
    }
    if (length > ANSL_MAX_HOST) {
        return ansl_error(error, error_size,
                          "host exceeds the %u byte limit", ANSL_MAX_HOST);
    }
    if (memchr(host, '\0', length) != NULL) {
        return ansl_error(error, error_size, "host contains a NUL byte");
    }
    if (allow_ip && ansl_ip_parse(host, length, &parsed)) return true;
    if (host[length - 1u] == '.') --length; /* one trailing root dot */
    if (length == 0u) {
        return ansl_error(error, error_size, "host must not be empty");
    }
    for (index = 0u; index <= length; ++index) {
        if (index == length || host[index] == '.') {
            size_t label_length = index - label_start;
            size_t i;
            if (label_length == 0u || label_length > 63u) {
                return ansl_error(error, error_size,
                                  "host has an empty or oversized label");
            }
            if (host[label_start] == '-' || host[index - 1u] == '-') {
                return ansl_error(error, error_size,
                                  "host label must not start or end with '-'");
            }
            for (i = label_start; i < index; ++i) {
                if (!hostname_character((unsigned char)host[i])) {
                    return ansl_error(error, error_size,
                                      "host contains an invalid character");
                }
            }
            label_start = index + 1u;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* CIDR                                                                      */
/* ------------------------------------------------------------------------- */

bool ansl_cidr_parse(const char *text, size_t length, AnslIp *address,
                     unsigned *prefix) {
    const char *slash;
    size_t address_length;
    size_t prefix_length;
    size_t index;
    unsigned value = 0u;
    unsigned maximum;
    if (text == NULL || address == NULL || prefix == NULL || length == 0u)
        return false;
    slash = (const char *)memchr(text, '/', length);
    if (slash == NULL) return false;
    if (memchr(slash + 1, '/', (size_t)(text + length - (slash + 1))) != NULL)
        return false;
    address_length = (size_t)(slash - text);
    prefix_length = length - address_length - 1u;
    if (prefix_length == 0u || prefix_length > 3u) return false;
    if (!ansl_ip_parse(text, address_length, address)) return false;
    for (index = 0u; index < prefix_length; ++index) {
        unsigned char c = (unsigned char)slash[1u + index];
        if (c < '0' || c > '9') return false;
        value = value * 10u + (unsigned)(c - '0');
    }
    maximum = address->version == 4 ? 32u : 128u;
    if (value > maximum) return false;
    *prefix = value;
    return true;
}

void ansl_ip_mask(const AnslIp *address, unsigned prefix, AnslIp *mask) {
    size_t length;
    size_t index;
    if (address == NULL || mask == NULL) return;
    memset(mask, 0, sizeof(*mask));
    mask->version = address->version;
    length = address->version == 4 ? 4u : 16u;
    for (index = 0u; index < length; ++index) {
        unsigned bits = prefix > index * 8u ? prefix - (unsigned)(index * 8u) : 0u;
        if (bits >= 8u) {
            mask->bytes[index] = 0xffu;
        } else if (bits != 0u) {
            mask->bytes[index] = (unsigned char)(0xffu << (8u - bits));
        }
    }
}

void ansl_ip_network(const AnslIp *address, unsigned prefix, AnslIp *network) {
    AnslIp mask;
    size_t length;
    size_t index;
    if (address == NULL || network == NULL) return;
    ansl_ip_mask(address, prefix, &mask);
    *network = *address;
    length = address->version == 4 ? 4u : 16u;
    for (index = 0u; index < length; ++index)
        network->bytes[index] &= mask.bytes[index];
}

void ansl_ip_last(const AnslIp *address, unsigned prefix, AnslIp *last) {
    AnslIp mask;
    size_t length;
    size_t index;
    if (address == NULL || last == NULL) return;
    ansl_ip_mask(address, prefix, &mask);
    *last = *address;
    length = address->version == 4 ? 4u : 16u;
    for (index = 0u; index < length; ++index)
        last->bytes[index] |= (unsigned char)~mask.bytes[index];
}

void ansl_ip_increment(AnslIp *ip) {
    size_t length;
    size_t index;
    if (ip == NULL) return;
    length = ip->version == 4 ? 4u : 16u;
    for (index = length; index > 0u; --index) {
        if (++ip->bytes[index - 1u] != 0u) break;
    }
}

void ansl_ip_decrement(AnslIp *ip) {
    size_t length;
    size_t index;
    if (ip == NULL) return;
    length = ip->version == 4 ? 4u : 16u;
    for (index = length; index > 0u; --index) {
        if (ip->bytes[index - 1u]-- != 0u) break;
    }
}

static bool pow2_decimal(unsigned bits, char *buffer, size_t buffer_size) {
    char digits[64];
    size_t length = 1u;
    unsigned bit;
    if (bits > 128u || buffer == NULL || buffer_size == 0u) return false;
    digits[0] = '1';
    for (bit = 0u; bit < bits; ++bit) {
        int carry = 0;
        size_t index = length;
        while (index > 0u) {
            int value = (digits[index - 1u] - '0') * 2 + carry;
            digits[index - 1u] = (char)('0' + value % 10);
            carry = value / 10;
            --index;
        }
        if (carry != 0) {
            if (length + 1u >= sizeof(digits)) return false;
            memmove(digits + 1u, digits, length);
            digits[0] = (char)('0' + carry);
            ++length;
        }
    }
    if (length + 1u > buffer_size) return false;
    memcpy(buffer, digits, length);
    buffer[length] = '\0';
    return true;
}

bool ansl_address_count(const AnslIp *address, unsigned prefix,
                        char *buffer, size_t buffer_size) {
    if (address == NULL || buffer == NULL || buffer_size == 0u) return false;
    if (address->version == 4) {
        uint64_t total;
        uint64_t usable;
        int written;
        if (prefix > 32u) return false;
        total = (uint64_t)1u << (32u - prefix);
        usable = prefix <= 30u ? total - 2u : total;
        written = snprintf(buffer, buffer_size, "%llu",
                           (unsigned long long)usable);
        return written > 0 && (size_t)written < buffer_size;
    }
    if (address->version == 6) {
        if (prefix > 128u) return false;
        return pow2_decimal(128u - prefix, buffer, buffer_size);
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Public wrappers                                                           */
/* ------------------------------------------------------------------------- */

static bool parse_text_ip(const AphelionValue *arguments, size_t index,
                          AnslIp *ip, const char *function, char *error,
                          size_t error_size) {
    const char *text;
    size_t length;
    if (!ansl_text_arg(&arguments[index], &text, &length)) {
        return ansl_error(error, error_size, "%s expects a text argument",
                          function);
    }
    if (!ansl_ip_parse(text, length, ip)) {
        return ansl_error(error, error_size,
                          "%s received an invalid IP address", function);
    }
    return true;
}

bool ansl_invoke_is_ipv4(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp ip;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size, "is_ipv4 expects a text argument");
    }
    return ansl_make_signal(ansl_ip_parse(text, length, &ip) && ip.version == 4,
                            result);
}

bool ansl_invoke_is_ipv6(const AphelionValue *arguments, size_t argument_count,
                         AphelionValue *result, char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp ip;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size, "is_ipv6 expects a text argument");
    }
    return ansl_make_signal(ansl_ip_parse(text, length, &ip) && ip.version == 6,
                            result);
}

bool ansl_invoke_is_ip(const AphelionValue *arguments, size_t argument_count,
                       AphelionValue *result, char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp ip;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size, "is_ip expects a text argument");
    }
    return ansl_make_signal(ansl_ip_parse(text, length, &ip), result);
}

bool ansl_invoke_is_private_ip(const AphelionValue *arguments,
                               size_t argument_count, AphelionValue *result,
                               char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp ip;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size,
                          "is_private_ip expects a text argument");
    }
    if (!ansl_ip_parse(text, length, &ip)) {
        return ansl_make_signal(false, result);
    }
    return ansl_make_signal(ansl_ip_is_private(&ip), result);
}

bool ansl_invoke_ip_version(const AphelionValue *arguments,
                            size_t argument_count, AphelionValue *result,
                            char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp ip;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size,
                          "ip_version expects a text argument");
    }
    *result = aphelion_value_whole(ansl_ip_parse(text, length, &ip)
                                       ? (int64_t)ip.version
                                       : 0);
    return true;
}

bool ansl_invoke_ip_class(const AphelionValue *arguments,
                          size_t argument_count, AphelionValue *result,
                          char *error, size_t error_size) {
    AnslIp ip;
    const char *classification;
    (void)argument_count;
    if (!parse_text_ip(arguments, 0u, &ip, "ip_class", error, error_size))
        return false;
    classification = ansl_ip_class(&ip);
    return ansl_make_text(classification, strlen(classification), result,
                          error, error_size);
}

bool ansl_invoke_normalize_ip(const AphelionValue *arguments,
                              size_t argument_count, AphelionValue *result,
                              char *error, size_t error_size) {
    char buffer[64];
    AnslIp ip;
    (void)argument_count;
    if (!parse_text_ip(arguments, 0u, &ip, "normalize_ip", error, error_size))
        return false;
    if (!ansl_ip_format(&ip, buffer, sizeof(buffer))) {
        return ansl_error(error, error_size,
                          "could not format the normalized IP address");
    }
    return ansl_make_text(buffer, strlen(buffer), result, error, error_size);
}

static bool cidr_from_argument(const AphelionValue *arguments,
                               AnslIp *address, unsigned *prefix,
                               const char *function, char *error,
                               size_t error_size) {
    const char *text;
    size_t length;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size, "%s expects a text argument",
                          function);
    }
    if (!ansl_cidr_parse(text, length, address, prefix)) {
        return ansl_error(error, error_size,
                          "%s received an invalid CIDR address", function);
    }
    return true;
}

bool ansl_invoke_cidr_info(const AphelionValue *arguments,
                           size_t argument_count, AphelionValue *result,
                           char *error, size_t error_size) {
    AnslIp address;
    AnslIp network;
    AnslIp last;
    AnslIp mask;
    AnslIp first_host;
    AnslIp last_host;
    unsigned prefix;
    char address_text[64];
    char network_text[64];
    char last_text[64];
    char mask_text[64];
    char first_text[64];
    char final_text[64];
    char count_text[64];
    AnslReport report;
    (void)argument_count;
    if (!cidr_from_argument(arguments, &address, &prefix, "cidr_info",
                            error, error_size))
        return false;
    ansl_ip_network(&address, prefix, &network);
    ansl_ip_last(&address, prefix, &last);
    ansl_ip_mask(&address, prefix, &mask);
    first_host = network;
    last_host = last;
    if (address.version == 4) {
        if (prefix <= 30u) {
            ansl_ip_increment(&first_host);
            ansl_ip_decrement(&last_host);
        }
    }
    if (!ansl_ip_format(&address, address_text, sizeof(address_text)) ||
        !ansl_ip_format(&network, network_text, sizeof(network_text)) ||
        !ansl_ip_format(&last, last_text, sizeof(last_text)) ||
        !ansl_ip_format(&mask, mask_text, sizeof(mask_text)) ||
        !ansl_ip_format(&first_host, first_text, sizeof(first_text)) ||
        !ansl_ip_format(&last_host, final_text, sizeof(final_text)) ||
        !ansl_address_count(&address, prefix, count_text, sizeof(count_text))) {
        return ansl_error(error, error_size,
                          "could not calculate CIDR information");
    }
    ansl_report_init(&report);
    if (!ansl_report_add(&report, "valid", "bright") ||
        !ansl_report_add_whole(&report, "version", address.version) ||
        !ansl_report_addf(&report, "cidr", "%s/%u", address_text, prefix) ||
        !ansl_report_add(&report, "network", network_text) ||
        !ansl_report_add(&report, "broadcast",
                         address.version == 4 ? last_text : "") ||
        !ansl_report_add(&report, "netmask", mask_text) ||
        !ansl_report_add_whole(&report, "prefix", (int64_t)prefix) ||
        !ansl_report_add(&report, "addresses", count_text) ||
        !ansl_report_add(&report, "first_host", first_text) ||
        !ansl_report_add(&report, "last_host", final_text)) {
        ansl_report_free(&report);
        return ansl_error(error, error_size,
                          "out of memory building the CIDR report");
    }
    return ansl_report_finish(&report, result, error, error_size);
}

bool ansl_invoke_network_address(const AphelionValue *arguments,
                                 size_t argument_count, AphelionValue *result,
                                 char *error, size_t error_size) {
    AnslIp address;
    AnslIp network;
    unsigned prefix;
    char buffer[64];
    (void)argument_count;
    if (!cidr_from_argument(arguments, &address, &prefix, "network_address",
                            error, error_size))
        return false;
    ansl_ip_network(&address, prefix, &network);
    if (!ansl_ip_format(&network, buffer, sizeof(buffer))) {
        return ansl_error(error, error_size,
                          "could not format the network address");
    }
    return ansl_make_text(buffer, strlen(buffer), result, error, error_size);
}

bool ansl_invoke_broadcast_address(const AphelionValue *arguments,
                                   size_t argument_count, AphelionValue *result,
                                   char *error, size_t error_size) {
    AnslIp address;
    AnslIp last;
    unsigned prefix;
    char buffer[64];
    (void)argument_count;
    if (!cidr_from_argument(arguments, &address, &prefix, "broadcast_address",
                            error, error_size))
        return false;
    if (address.version != 4) {
        return ansl_error(error, error_size,
                          "broadcast addresses are defined only for IPv4");
    }
    ansl_ip_last(&address, prefix, &last);
    if (!ansl_ip_format(&last, buffer, sizeof(buffer))) {
        return ansl_error(error, error_size,
                          "could not format the broadcast address");
    }
    return ansl_make_text(buffer, strlen(buffer), result, error, error_size);
}

bool ansl_invoke_subnet_mask(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size) {
    AnslIp address;
    AnslIp mask;
    unsigned prefix;
    char buffer[64];
    (void)argument_count;
    if (!cidr_from_argument(arguments, &address, &prefix, "subnet_mask",
                            error, error_size))
        return false;
    ansl_ip_mask(&address, prefix, &mask);
    if (!ansl_ip_format(&mask, buffer, sizeof(buffer))) {
        return ansl_error(error, error_size,
                          "could not format the subnet mask");
    }
    return ansl_make_text(buffer, strlen(buffer), result, error, error_size);
}

bool ansl_invoke_ip_in_range(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size) {
    const char *text;
    size_t length;
    AnslIp address;
    AnslIp network;
    AnslIp mask;
    AnslIp cidr_address;
    unsigned prefix;
    size_t bytes;
    size_t index;
    bool inside = true;
    (void)argument_count;
    if (!ansl_text_arg(&arguments[0], &text, &length)) {
        return ansl_error(error, error_size,
                          "ip_in_range expects two text arguments");
    }
    if (!ansl_ip_parse(text, length, &address)) {
        return ansl_error(error, error_size,
                          "ip_in_range received an invalid IP address");
    }
    if (!ansl_text_arg(&arguments[1], &text, &length) ||
        !ansl_cidr_parse(text, length, &cidr_address, &prefix)) {
        return ansl_error(error, error_size,
                          "ip_in_range received an invalid CIDR address");
    }
    if (address.version != cidr_address.version) {
        return ansl_make_signal(false, result);
    }
    ansl_ip_network(&cidr_address, prefix, &network);
    ansl_ip_mask(&cidr_address, prefix, &mask);
    bytes = address.version == 4 ? 4u : 16u;
    for (index = 0u; index < bytes; ++index) {
        if ((address.bytes[index] & mask.bytes[index]) != network.bytes[index]) {
            inside = false;
            break;
        }
    }
    return ansl_make_signal(inside, result);
}
