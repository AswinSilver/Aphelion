# Memory management in Aphelion

Aphelion does **not** have a tracing garbage collector. Runtime storage is
managed with explicit ownership and reference counting, and a value that is no
longer reachable is released when its last owner is destroyed. This document
describes the design that is actually implemented, the ownership rules the VM
and bytecode loader follow, and the audit performed for the Records feature.

The short version:

- Scalar values (`whole`, `decimal`, `signal`, `glyph`, `hollow`, `silent`,
  function handles) are copied by value and own no heap storage.
- `text`, typed lists, and records own heap storage with a `size_t references`
  count. Copies retain; destruction releases; the last release frees.
- Lists and records are immutable. Mutation is expressed as a new value
  (copy-on-write), so a retained alias never observes a change.
- There is no cycle collector. The language prevents record cycles by rejecting
  recursive record types, and lists are scalar-only, so cycles cannot be built
  from Aphelion source.
- Reference counts are not atomic and the VM is not thread-safe. One VM must
  not be run from multiple threads at once.

## Value representation

`include/aphelion/value.h` defines the tagged `AphelionValue` union. Only three
tags carry owned pointers:

```c
struct AphelionText {
    size_t references;
    size_t length;
    char bytes[];
};

struct AphelionList {
    size_t references;
    size_t length;
    AphelionValueType element_type;
    AphelionValue items[];
};

struct AphelionRecord {
    size_t references;
    AphelionText *type_name;
    size_t field_count;
    struct AphelionRecordField {
        AphelionText *name;
        AphelionValue value;
    } fields[];
};
```

Text is length-delimited and may contain embedded NUL bytes. A record owns its
type-name text, every field-name text, and a retained reference to every field
value (which may itself be text, a list, or another record). Lists own retained
references to each element.

## Ownership rules

1. Every constructor returns a value that the caller owns:
   `aphelion_value_text*`, `aphelion_value_list`, and `aphelion_value_record`.
   The caller must eventually call `aphelion_value_destroy`.
2. `aphelion_value_copy` returns a retained copy. The source stays owned by its
   current owner. The copy must be destroyed independently.
3. `aphelion_value_move` transfers the reference out of a value and resets the
   source to `hollow`, so exactly one destroy is needed afterwards.
4. `aphelion_value_destroy` releases owned payloads and resets the value to
   `hollow`; destroying a `hollow` value is a no-op. Destruction of a record
   releases field names, field values, and the type name before freeing the
   record allocation.
5. A borrowed value (for example, a function argument inspected by a native
   binding) must not be destroyed by the borrower. Native helpers that return
   new text allocate a fresh owned value.
6. The bytecode constant pool, VM operand stack, globals, local slots, and call
   frames each own exactly one reference to the values they store. Stack slots
   below the current frame's locals floor are never popped by operand
   instructions.

### Copy-on-write field assignment

`aphelion_value_record_set` does not mutate the input record. It allocates a new
record with the same type name and field names (retained) and copies every field
value, substituting the new value for the selected field. The caller then owns a
new record and can release the old one. Nested assignment compiles to a chain of
`GET_FIELD`/`SET_FIELD` operations, so every record along the path is copied.
This is why `shift` field assignment cannot change a value retained through an
alias.

## Error and allocation-failure behaviour

- Constructors validate their inputs (non-empty type/field names, duplicate
  field names rejected, no `uninitialized`/`silent` field values) and return
  `hollow` on invalid input or allocation failure.
- Partial construction is safe. A record is allocated with `calloc`, so fields
  that have not been initialized yet are zeroed. If a later field-name
  allocation fails, the partially built record is destroyed through the normal
  path; zeroed field values are `hollow` and `text_release(NULL)` is a no-op.
- The compiler and bytecode writer return failure with a diagnostic when an
  allocation fails. The caller destroys the partially built bytecode and AST.
- The VM stops on the first runtime error. Cleanup destroys every remaining
  operand, local, global, frame, and input/output resource.
- Reference counts saturate at `SIZE_MAX` rather than wrapping. A saturated
  object is treated as permanently pinned and is not freed; this is a defensive
  policy, not a normal state.

## Audit performed for this release

The audit covered the value layer, bytecode reader/writer, compiler, VM, module
linker, disassembler, native-module boundaries, and the new Records paths.

| Area | Result |
| --- | --- |
| Reference-count underflow | No underflow path found. `destroy` treats `hollow` and `NULL` payloads as no-ops; copies always precede releases. |
| Double free | No double free found in normal or error paths. Move/destroy pairs and VM stack ownership were traced for text, lists, and records. |
| Leaks on success | No leaks observed in the allocation-tracking C driver; the full CLI suite and the raw record bytecode test pass with `test_alloc_live() == 0`. |
| Leaks on error | The C driver forces an allocation failure at every allocation point, including record construction and nested field assignment, and checks for live allocations. |
| Ownership transfer | Constructors return owned values; `aphelion_value_move` is the only transfer primitive; VM `push_move`/`pop_move` preserve the one-owner rule. |
| Use after free | Field lookup returns a retained copy. `SET_FIELD` copies the new value and never retains a pointer to the caller's slot. Native values are copied before crossing the boundary. |
| Module linking | Record items are freed through the `AST_TOP_RECORD` arm rather than the statement arm; functions, records, and statements use their matching arms. |
| Parser member-access OOM | Fault injection found a pre-existing bug: when copying a member name failed, the parser freed the new member node (which owned the target expression) and then returned that freed target. Fixed by detaching the target before freeing the node. The Records allocation scenario exercises this path, and the sweep now passes. |
| Record recursion | Recursive record declarations are rejected by the semantic pass, so a record cannot contain itself directly or indirectly. |
| Lists of records | Rejected; list storage remains scalar-only. Records may contain list fields. |
| Bytecode validation | `ASSEMBLE`, `GET_FIELD`, and `SET_FIELD` validate operand ranges and require non-empty, NUL-free text constants before execution. |
| Native-function ownership | ANSL/ACSL return values are constructed as fresh owned `AphelionValue` objects; the VM releases them like any other value. |

The audit found one pre-existing memory-safety defect: a failed member-name
allocation in the parser could free the target expression and then return it,
leading to a later double free. The new Records allocation scenario exposed it;
the fix detaches the target before freeing the partial member node. After the
fix, the allocation sweep passes for every scenario and every injected failure
point. Passing these tests is not a formal proof of safety, and it is not an
independent security audit.

## Tests that exercise memory behaviour

- `tests/support/core_checks.c` runs the parser, semantic checker, compiler, and
  VM with a failure injected at every allocation point. The Records scenarios
  include nested construction, field assignment, text fields with embedded NUL
  bytes, and a deliberate runtime assertion failure.
- `tests/test_records.py` covers reference-counted copy-on-write behaviour,
  nested assignment, module boundaries, malformed record bytecode, and raw
  record bytecode execution through the leak-checking C driver.
- `tests/test_core_checks.py` runs the allocation sweep and hostile instruction
  streams.
- The Makefile/CMake sanitizer targets run the suite under ASan/UBSan where the
  toolchain supports it; CI is the authoritative Linux/sanitizer gate.

## What this design does not provide

- No cycle collection. Cycles cannot be created from Aphelion source because
  recursive record types and lists of records are rejected, but an embedder
  that constructs values directly through the C API must still respect
  ownership and avoid creating cycles.
- No concurrent reference counting and no thread safety.
- No generational or moving GC; pointers to `AphelionText`, `AphelionList`, and
  `AphelionRecord` allocations are stable until the last reference is released.
- No finalizers and no weak references.
- No claim that reference counting makes hostile bytecode safe by itself. The
  bytecode loader and VM perform explicit structural validation, and hostile
  files are expected to fail with a diagnostic rather than execute unchecked.
