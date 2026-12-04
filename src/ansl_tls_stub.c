/*
 * ANSL TLS stubs for builds configured without OpenSSL.
 *
 * The ANSL registry keeps its TLS slots so native indices in existing .apb
 * files stay stable.  The compiler rejects direct TLS calls in this
 * configuration; these stubs make the same configuration safe for bytecode
 * that reaches the VM directly.
 */

#include "ansl_internal.h"

#if !APHELION_ENABLE_ANSL_TLS

static bool tls_unavailable(char *error, size_t error_size) {
    return ansl_error(error, error_size,
                      "ANSL TLS functions are unavailable in this build; "
                      "rebuild with APHELION_ENABLE_ANSL_TLS=ON");
}

bool ansl_invoke_tls_inspect(const AphelionValue *arguments,
                             size_t argument_count, AphelionValue *result,
                             char *error, size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

bool ansl_invoke_tls_inspect_timeout(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

bool ansl_invoke_tls_verify(const AphelionValue *arguments,
                            size_t argument_count, AphelionValue *result,
                            char *error, size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

bool ansl_invoke_tls_verify_timeout(const AphelionValue *arguments,
                                    size_t argument_count,
                                    AphelionValue *result, char *error,
                                    size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

bool ansl_invoke_tls_certificate_pem(const AphelionValue *arguments,
                                     size_t argument_count,
                                     AphelionValue *result, char *error,
                                     size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

bool ansl_invoke_tls_certificate_pem_timeout(const AphelionValue *arguments,
                                             size_t argument_count,
                                             AphelionValue *result,
                                             char *error, size_t error_size) {
    (void)arguments;
    (void)argument_count;
    (void)result;
    return tls_unavailable(error, error_size);
}

#endif /* !APHELION_ENABLE_ANSL_TLS */
