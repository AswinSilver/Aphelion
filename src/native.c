#include "aphelion/native.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/*
 * The native registry is shared by every compiled-in module.  Module tables
 * are concatenated in a fixed order; ACSL remains first so the native index
 * embedded in existing .apb files is stable.
 */

static bool native_error(char *error, size_t error_size, const char *format,
                         ...) {
    va_list arguments;
    if (error != NULL && error_size != 0u) {
        va_start(arguments, format);
        (void)vsnprintf(error, error_size, format, arguments);
        va_end(arguments);
    }
    return false;
}

unsigned aphelion_native_function_count(void) {
    unsigned acsl_count = 0u;
    unsigned ansl_count = 0u;
#if APHELION_ENABLE_ACSL
    (void)aphelion_acsl_function_table(&acsl_count);
#else
    /* Reserve ACSL's index range even when the module is absent so ANSL
     * indices and precompiled .apb files keep their meaning. */
    acsl_count = APHELION_ACSL_FUNCTION_COUNT;
#endif
    (void)aphelion_ansl_function_table(&ansl_count);
    return acsl_count + ansl_count;
}

const AphelionNativeFunction *aphelion_native_function_at(unsigned index) {
    unsigned acsl_count = 0u;
    unsigned ansl_count = 0u;
    const AphelionNativeFunction *acsl = NULL;
    const AphelionNativeFunction *ansl =
        aphelion_ansl_function_table(&ansl_count);
#if APHELION_ENABLE_ACSL
    acsl = aphelion_acsl_function_table(&acsl_count);
#else
    acsl_count = APHELION_ACSL_FUNCTION_COUNT;
#endif
    if (index < acsl_count) return acsl != NULL ? &acsl[index] : NULL;
    index -= acsl_count;
    if (index < ansl_count) return &ansl[index];
    return NULL;
}

int aphelion_native_find(const char *module, const char *name) {
    unsigned count;
    unsigned i;
    if (module == NULL || name == NULL) return -1;
    count = aphelion_native_function_count();
    for (i = 0u; i < count; ++i) {
        const AphelionNativeFunction *function =
            aphelion_native_function_at(i);
        if (function != NULL && strcmp(function->module, module) == 0 &&
            strcmp(function->name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static bool native_runtime_type_matches(AphelionNativeParam expected,
                                        const AphelionValue *value) {
    if (value == NULL) return false;
    switch (expected) {
    case APHELION_NATIVE_PARAM_TEXT:
        return value->type == APHELION_VALUE_TEXT && value->as.text != NULL;
    case APHELION_NATIVE_PARAM_WHOLE:
        return value->type == APHELION_VALUE_WHOLE;
    case APHELION_NATIVE_PARAM_SIGNAL:
        return value->type == APHELION_VALUE_SIGNAL;
    case APHELION_NATIVE_PARAM_ANY:
        return value->type != APHELION_VALUE_UNINITIALIZED;
    default:
        return false;
    }
}

static const char *native_type_name(AphelionNativeParam expected) {
    switch (expected) {
    case APHELION_NATIVE_PARAM_TEXT: return "text";
    case APHELION_NATIVE_PARAM_WHOLE: return "whole";
    case APHELION_NATIVE_PARAM_SIGNAL: return "signal";
    default: return "value";
    }
}

bool aphelion_native_call(unsigned index, const AphelionValue *arguments,
                          size_t argument_count, AphelionValue *result,
                          char *error, size_t error_size) {
    const AphelionNativeFunction *function;
    AphelionValue produced;
    size_t i;

    if (result == NULL) {
        return native_error(error, error_size,
                            "native result pointer is missing");
    }
    *result = aphelion_value_hollow();
    function = aphelion_native_function_at(index);
    if (function == NULL) {
        if (index < APHELION_ACSL_FUNCTION_COUNT &&
            !aphelion_native_module_available(APHELION_NATIVE_MODULE_ACSL)) {
            return native_error(
                error, error_size,
                "native module 'acsl' is unavailable in this build "
                "(compiled without ACSL support)");
        }
        return native_error(error, error_size,
                            "native function index is invalid");
    }
    if (argument_count != function->arity) {
        return native_error(error, error_size,
                            "%s expects %u argument%s, got %zu",
                            function->signature, function->arity,
                            function->arity == 1u ? "" : "s", argument_count);
    }
    for (i = 0u; i < argument_count; ++i) {
        if (!native_runtime_type_matches(function->parameters[i],
                                         &arguments[i])) {
            return native_error(error, error_size,
                                "argument %zu to %s must be %s", i + 1u,
                                function->signature,
                                native_type_name(function->parameters[i]));
        }
    }
    produced = aphelion_value_hollow();
    if (!function->invoke(arguments, argument_count, &produced, error,
                          error_size)) {
        aphelion_value_destroy(&produced);
        if (error != NULL && error_size != 0u && error[0] == '\0') {
            (void)snprintf(error, error_size, "%s failed",
                           function->signature);
        }
        return false;
    }
    *result = produced;
    return true;
}
