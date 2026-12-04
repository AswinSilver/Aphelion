/*
 * Allocation-failure and runtime-validation checks for the ANSL native module.
 *
 * Every allocation point inside the offline ANSL paths is failed in turn.  The
 * driver links the production sources with the test allocator, so a leak in a
 * report buffer or an address list shows up as a non-zero live count.
 */

#include "fail_alloc.h"

#include "aphelion/native.h"

#include <stdio.h>
#include <string.h>

#define OK 1
#define CLEAN_FAILURE 0
#define BUG (-1)

static int text_equals(const AphelionValue *value, const char *expected) {
    size_t length = strlen(expected);
    return value->type == APHELION_VALUE_TEXT && value->as.text != NULL &&
           value->as.text->length == length &&
           memcmp(value->as.text->bytes, expected, length) == 0;
}

static AphelionValue text_value(const char *bytes) {
    return aphelion_value_text(bytes);
}

static int find(const char *name) {
    return aphelion_native_find("ansl", name);
}

static int call(unsigned index, AphelionValue *arguments, size_t argument_count,
                AphelionValue *result, char *error, size_t error_size) {
    return aphelion_native_call(index, arguments, argument_count, result,
                                error, error_size) ? OK : CLEAN_FAILURE;
}

static int expect_failure(int status, AphelionValue *result, char *error) {
    if (status == OK) return BUG;
    if (error[0] == '\0') return BUG;
    if (result->type != APHELION_VALUE_HOLLOW) return BUG;
    return CLEAN_FAILURE;
}

/* --------------------------------------------------------------------- */

static int body_normalize_ip(size_t failure) {
    AphelionValue arguments[1];
    AphelionValue result = aphelion_value_hollow();
    char error[256] = {0};
    int status;
    (void)failure;
    arguments[0] = text_value("2001:0DB8:0000:0000:0000:0000:0000:0001");
    if (arguments[0].type != APHELION_VALUE_TEXT) return CLEAN_FAILURE;
    status = call((unsigned)find("normalize_ip"), arguments, 1u, &result,
                  error, sizeof(error));
    if (status == OK && !text_equals(&result, "2001:db8::1")) status = BUG;
    if (status != OK) {
        if (expect_failure(status, &result, error) == BUG) status = BUG;
    }
    aphelion_value_destroy(&result);
    aphelion_value_destroy(&arguments[0]);
    return status;
}

static int body_cidr_info(size_t failure) {
    AphelionValue arguments[1];
    AphelionValue result = aphelion_value_hollow();
    AphelionValue field_arguments[2];
    AphelionValue field = aphelion_value_hollow();
    char error[256] = {0};
    int status;
    (void)failure;
    arguments[0] = text_value("192.168.1.10/24");
    if (arguments[0].type != APHELION_VALUE_TEXT) return CLEAN_FAILURE;
    status = call((unsigned)find("cidr_info"), arguments, 1u, &result, error,
                  sizeof(error));
    if (status == OK) {
        field_arguments[0] = aphelion_value_move(&result);
        field_arguments[1] = text_value("network");
        if (field_arguments[1].type != APHELION_VALUE_TEXT) {
            status = CLEAN_FAILURE;
        } else {
            status = call((unsigned)find("report_field"), field_arguments, 2u,
                          &field, error, sizeof(error));
            if (status == OK && !text_equals(&field, "192.168.1.0")) status = BUG;
            if (status != OK) {
                if (expect_failure(status, &field, error) == BUG) status = BUG;
            }
        }
        aphelion_value_destroy(&field_arguments[1]);
        aphelion_value_destroy(&field_arguments[0]);
    } else if (expect_failure(status, &result, error) == BUG) {
        status = BUG;
    }
    aphelion_value_destroy(&field);
    aphelion_value_destroy(&result);
    aphelion_value_destroy(&arguments[0]);
    return status;
}

static int body_address_helpers(size_t failure) {
    AphelionValue arguments[1];
    AphelionValue result = aphelion_value_hollow();
    char error[256] = {0};
    int status;
    (void)failure;
    arguments[0] = text_value("10.1.2.3/8");
    if (arguments[0].type != APHELION_VALUE_TEXT) return CLEAN_FAILURE;
    status = call((unsigned)find("subnet_mask"), arguments, 1u, &result, error,
                  sizeof(error));
    if (status == OK && !text_equals(&result, "255.0.0.0")) status = BUG;
    if (status != OK && expect_failure(status, &result, error) == BUG)
        status = BUG;
    aphelion_value_destroy(&result);
    result = aphelion_value_hollow();
    status = call((unsigned)find("network_address"), arguments, 1u, &result,
                  error, sizeof(error));
    if (status == OK && !text_equals(&result, "10.0.0.0")) status = BUG;
    if (status != OK && expect_failure(status, &result, error) == BUG)
        status = BUG;
    aphelion_value_destroy(&result);
    result = aphelion_value_hollow();
    status = call((unsigned)find("broadcast_address"), arguments, 1u, &result,
                  error, sizeof(error));
    if (status == OK && !text_equals(&result, "10.255.255.255")) status = BUG;
    if (status != OK && expect_failure(status, &result, error) == BUG)
        status = BUG;
    aphelion_value_destroy(&result);
    aphelion_value_destroy(&arguments[0]);
    return status;
}

static int body_resolve_literal(size_t failure) {
    AphelionValue arguments[2];
    AphelionValue result = aphelion_value_hollow();
    char error[256] = {0};
    int status;
    (void)failure;
    arguments[0] = text_value("127.0.0.1");
    arguments[1] = aphelion_value_whole(1000);
    if (arguments[0].type != APHELION_VALUE_TEXT) return CLEAN_FAILURE;
    status = call((unsigned)find("resolve_with_timeout"), arguments, 2u,
                  &result, error, sizeof(error));
    if (status == OK &&
        (result.type != APHELION_VALUE_LIST || result.as.list == NULL ||
         result.as.list->length != 1u)) {
        status = BUG;
    }
    if (status != OK && expect_failure(status, &result, error) == BUG)
        status = BUG;
    aphelion_value_destroy(&result);
    aphelion_value_destroy(&arguments[0]);
    return status;
}

static int body_ip_in_range(size_t failure) {
    AphelionValue arguments[2];
    AphelionValue result = aphelion_value_hollow();
    char error[256] = {0};
    int status;
    (void)failure;
    arguments[0] = text_value("10.1.2.3");
    arguments[1] = text_value("10.0.0.0/8");
    if (arguments[0].type != APHELION_VALUE_TEXT ||
        arguments[1].type != APHELION_VALUE_TEXT) {
        aphelion_value_destroy(&arguments[0]);
        aphelion_value_destroy(&arguments[1]);
        return CLEAN_FAILURE;
    }
    status = call((unsigned)find("ip_in_range"), arguments, 2u, &result, error,
                  sizeof(error));
    if (status == OK &&
        (result.type != APHELION_VALUE_SIGNAL || result.as.signal != true)) {
        status = BUG;
    }
    if (status != OK) {
        if (expect_failure(status, &result, error) == BUG) status = BUG;
    }
    aphelion_value_destroy(&result);
    aphelion_value_destroy(&arguments[1]);
    aphelion_value_destroy(&arguments[0]);
    return status;
}

/* --------------------------------------------------------------------- */

static int sweep(const char *label, int (*body)(size_t)) {
    size_t attempts;
    size_t point;

    test_alloc_reset(0u);
    if (body(0u) != OK) {
        fprintf(stderr, "%s failed without an allocation failure\n", label);
        return BUG;
    }
    attempts = test_alloc_attempts();
    if (test_alloc_live() != 0u) {
        fprintf(stderr, "%s leaked %zu allocations\n", label,
                test_alloc_live());
        return BUG;
    }
    for (point = 1u; point <= attempts; ++point) {
        int status;
        test_alloc_reset(point);
        status = body(point);
        if (status == BUG) {
            fprintf(stderr, "%s misbehaved at allocation %zu\n", label, point);
            return BUG;
        }
        if (test_alloc_live() != 0u) {
            fprintf(stderr, "%s leaked %zu allocations at point %zu\n", label,
                    test_alloc_live(), point);
            return BUG;
        }
    }
    printf("%s swept %zu allocation failures\n", label, attempts);
    return 0;
}

static int validation_checks(void) {
    AphelionValue arguments[3];
    AphelionValue result = aphelion_value_hollow();
    char error[256] = {0};

    /* Invalid IP text is rejected with a non-empty diagnostic. */
    arguments[0] = text_value("999.1.2.3");
    if (call((unsigned)find("ip_class"), arguments, 1u, &result, error,
             sizeof(error)) == OK ||
        error[0] == '\0' || result.type != APHELION_VALUE_HOLLOW) {
        fputs("invalid IP validation failed\n", stderr);
        aphelion_value_destroy(&arguments[0]);
        return BUG;
    }
    aphelion_value_destroy(&arguments[0]);

    /* Port zero and timeout zero are rejected before any network work. */
    arguments[0] = text_value("127.0.0.1");
    arguments[1] = aphelion_value_whole(0);
    error[0] = '\0';
    if (call((unsigned)find("tcp_check"), arguments, 2u, &result, error,
             sizeof(error)) == OK ||
        strstr(error, "port") == NULL) {
        fputs("port validation failed\n", stderr);
        aphelion_value_destroy(&arguments[0]);
        return BUG;
    }
    error[0] = '\0';
    arguments[1] = aphelion_value_whole(80);
    arguments[2] = aphelion_value_whole(0);
    if (call((unsigned)find("tcp_check_with_timeout"), arguments, 3u, &result,
             error, sizeof(error)) == OK ||
        strstr(error, "timeout") == NULL) {
        fputs("timeout validation failed\n", stderr);
        aphelion_value_destroy(&arguments[0]);
        return BUG;
    }

    /* An absent report field yields an empty text, not an error. */
    {
        AphelionValue fields[2];
        fields[0] = text_value("state=ok\n");
        fields[1] = text_value("missing");
        if (fields[0].type == APHELION_VALUE_TEXT &&
            fields[1].type == APHELION_VALUE_TEXT) {
            error[0] = '\0';
            if (call((unsigned)find("report_field"), fields, 2u, &result,
                     error, sizeof(error)) != OK ||
                !text_equals(&result, "")) {
                fputs("report field fallback failed\n", stderr);
                aphelion_value_destroy(&fields[1]);
                aphelion_value_destroy(&fields[0]);
                aphelion_value_destroy(&arguments[0]);
                return BUG;
            }
            aphelion_value_destroy(&result);
        }
        aphelion_value_destroy(&fields[1]);
        aphelion_value_destroy(&fields[0]);
    }
    aphelion_value_destroy(&arguments[0]);
    return 0;
}

int main(void) {
    if (sweep("normalize_ip", body_normalize_ip) != 0) return 1;
    if (sweep("cidr_info", body_cidr_info) != 0) return 1;
    if (sweep("address_helpers", body_address_helpers) != 0) return 1;
    if (sweep("resolve_literal", body_resolve_literal) != 0) return 1;
    if (sweep("ip_in_range", body_ip_in_range) != 0) return 1;
    test_alloc_reset(0u);
    if (validation_checks() != 0) return 1;
    if (test_alloc_live() != 0u) {
        fprintf(stderr, "validation checks leaked %zu allocations\n",
                test_alloc_live());
        return 1;
    }
    puts("ANSL allocation and validation checks passed");
    return 0;
}
