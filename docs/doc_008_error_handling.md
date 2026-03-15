# FigC — Error Handling

Complete reference for the `try`/`onerror`/`throw` system, error types, and propagation.

---

## Overview

FigC uses `try`/`onerror` for error handling (analogous to try/catch in other languages) and `throw` to raise errors. Errors that are not caught are reported with file, line, and a caret pointing to the source.

---

## try / onerror

### Block form

```fig
try {
    let x = 10 / 0
} onerror(e) {
    print("Caught:", e.message)
}
```

### Expression form

`try` can wrap a single expression:

```fig
try 10 / 0 onerror(e) {
    print("Caught:", e.message)
}
```

### Without error variable

The error variable is optional. Omit it when only the recovery matters:

```fig
try {
    let x = 10 / 0
} onerror {
    print("Something went wrong")
}
```

### try as expression

`try`/`onerror` returns a value. Use `return` inside `onerror` to provide a fallback:

```fig
let result = try {
    let x = 10 / 0
} onerror(e) {
    print("Error:", e.message)
    return 42
}

print(result)   # 42
```

When the `try` body succeeds, its last evaluated value is returned. When `onerror` has no `return`, the result is `null`:

```fig
let y = try {
    return 7
} onerror {
    return 0
}
print(y)   # 7

let z = try {
    let a = 1
} onerror {
    return 0
}
print(z)   # null
```

---

## Fast Try (`try?`)

Silently suppresses errors and returns `null`:

```fig
let res = try? 10 / 0
print(res)   # null
```

Combine with `??` for a fallback value:

```fig
let res = try? 10 / 0 ?? 100
print(res)   # 100
```

---

## throw

Raises an error with a message. The expression is converted to string:

```fig
throw("Something went wrong!")
```

Inside `try`, the error is caught by the nearest `onerror`:

```fig
try {
    throw("Something went wrong!")
} onerror(e) {
    print("Caught:", e.message)   # Caught: Something went wrong!
}
```

Outside `try`, the error is reported and execution stops.

---

## The Error Object

When caught with `onerror(e)`, the error is an object with two fields:

| Field     | Type   | Description                      |
|-----------|--------|----------------------------------|
| `message` | string | The error message                |
| `line`    | int    | The source line where it occurred |

```fig
try {
    throw("bad input")
} onerror(e) {
    print(e.message)   # bad input
    print(e.line)      # line number of the throw
}
```

---

## Error Propagation

Errors propagate up through the call stack until caught by a `try`/`onerror`:

```fig
fn risky() {
    throw("failure")
}

fn caller() {
    risky()
}

try {
    caller()
} onerror(e) {
    print(e.message)   # failure
}
```

If no `try` is present in the call chain, the error is reported to stderr with source context and a caret indicator:

```
  error in script.fig:10:5
    |
 10 | let x = 10 / 0
    |              ^
  division by zero
```

---

## Nested try

`try`/`onerror` blocks can be nested. The innermost handler catches the error:

```fig
try {
    try {
        throw("inner")
    } onerror(e) {
        print("Inner caught:", e.message)
    }
    throw("outer")
} onerror(e) {
    print("Outer caught:", e.message)
}
# Inner caught: inner
# Outer caught: outer
```

Maximum nesting depth is 64.

---

## Re-throwing

There is no dedicated re-throw keyword. To re-throw, use `throw` with the error message:

```fig
try {
    try {
        throw("original error")
    } onerror(e) {
        print("Logging:", e.message)
        throw(e.message)
    }
} onerror(e) {
    print("Final:", e.message)
}
```

---

## panic and assert

Two builtins produce errors that are catchable by `try`:

### panic

Terminates with an error. If inside `try`, the error is caught:

```fig
try {
    panic("critical failure")
} onerror(e) {
    print(e.message)   # panic: critical failure
}
```

### assert

Checks a condition. If falsy, raises an error:

```fig
try {
    assert(1 > 2, "math is broken")
} onerror(e) {
    print(e.message)   # assertion failed: math is broken
}
```

Both accept an optional message argument.

---

## Common Runtime Errors

| Error Message                                   | Cause                              |
|-------------------------------------------------|------------------------------------|
| `division by zero`                              | `/` or `%` with zero divisor       |
| `modulo by zero`                                | `%` with zero divisor              |
| `arithmetic requires numeric operands`          | Math on non-numeric types          |
| `cannot negate non-numeric value`               | Unary `-` on non-numeric           |
| `undefined variable 'x'`                        | Variable not declared              |
| `undefined function 'f'`                        | Function not declared              |
| `list index out of range`                       | Index beyond list bounds           |
| `string index out of range`                     | Index beyond string bounds         |
| `list index must be integer`                    | Non-integer index on list          |
| `cannot index this value`                       | Indexing non-indexable type        |
| `cannot access property of non-object`          | Dot access on non-object           |
| `try nesting too deep`                          | More than 64 nested try blocks     |

---

## Static Errors vs Runtime Errors

**Static errors** are detected before execution by the checker and block the program from running:

- Undeclared variables
- Duplicate declarations
- Wrong argument count for builtins and known functions
- `return` outside of a function

**Warnings** are reported but do not block execution:

- Unused variables, functions, or parameters
- Shadowing builtin names

**Runtime errors** occur during execution and can be caught with `try`/`onerror`:

- Division by zero, type mismatches, out-of-bounds access, `throw`, `panic`, `assert`

---

## Limitations

- No `finally` block
- No typed error catching — `onerror` catches all errors
- No custom error types — error objects always have `message` and `line`
- No stack trace — only the line number is captured
- Async errors result in a rejected future with a generic message
