# FigC — Functions

Complete reference for defining, calling, and composing functions.

---

## Definition

Functions are declared with the `fn` keyword:

```fig
fn greet() {
    print("Hello!")
}

greet()   # Hello!
```

Functions with parameters:

```fig
fn add(a, b) {
    return a + b
}

print(add(3, 5))   # 8
```

FigC has no distinction between functions and procedures. Every function returns a value — if no `return` is present, it returns `null`.

---

## Parameters

### Required

```fig
fn add(a, b) {
    return a + b
}
```

Missing arguments produce an error.

### Optional (`?`)

Parameters marked with `?` receive `null` when omitted:

```fig
fn greet(name?) {
    if (name == null) { print("hi") }
    else { print("hi " + name) }
}

greet()          # hi
greet("Joao")   # hi Joao
```

### Default values (`=`)

Default expressions are evaluated at call time and can reference earlier parameters:

```fig
fn add(a, b = 2) { return a + b }
print(add(3))      # 5
print(add(3, 4))   # 7

fn f(a, b = a + 1) { print(b) }
f(5)   # 6
```

### Rest parameters (`...`)

Collects all remaining arguments into a list. Must be the last parameter:

```fig
fn sum(first, ...rest) {
    let total = first
    for (r in rest) { total += r }
    return total
}

print(sum(1, 2, 3, 4))   # 10
```

### Parameter ordering rules

Required parameters must come before optional ones. A required parameter after an optional one produces an error:

```fig
# Error: required parameter 'b' after optional parameter
fn bad(a?, b) { }
```

### Limits

- Maximum 255 parameters per function
- Duplicate parameter names are not allowed
- A parameter named `_` suppresses unused warnings

---

## Return

### Explicit return

```fig
fn double(x) {
    return x * 2
}

print(double(5))   # 10
```

### Bare return

`return` without an expression returns `null`:

```fig
fn check(x) {
    if (x < 0) {
        return
    }
    return x * 2
}

print(check(-1))   # null
print(check(5))    # 10
```

### Implicit return

A function without any `return` statement returns `null`:

```fig
fn no_return() {
    let x = 10
}

print(no_return())   # null
```

### Top-level return

`return` at the top level exits the program.

---

## Anonymous Functions

Functions without a name, created with `fn(params) { body }`:

```fig
let double = fn(x) {
    return x * 2
}

print(double(5))   # 10
```

Anonymous functions are expressions — they can be assigned to variables, passed as arguments, or returned from other functions.

---

## First-Class Functions

Functions are values of type `function`. They can be stored, passed, and returned like any other value.

### Storing in variables

```fig
let op = fn(x) { return x * x }
print(op(4))   # 16
```

### Passing as arguments

```fig
fn apply(func, value) {
    return func(value)
}

let result = apply(fn(x) { return x * x }, 4)
print(result)   # 16
```

### Returning from functions

```fig
fn make_multiplier(factor) {
    return fn(x) {
        return x * factor
    }
}

let triple = make_multiplier(3)
print(triple(5))    # 15
print(triple(10))   # 30
```

### Type checking

```fig
let f = fn() { }
print(typeof(f))   # function
print(is_fn(f))    # true
```

Named functions display as `<fn name>`, anonymous as `<fn>`.

---

## Closures

Functions capture all variables visible at creation time. Captured values persist across calls:

```fig
fn counter() {
    let n = 0
    return fn() {
        n = n + 1
        return n
    }
}

let c = counter()
print(c())   # 1
print(c())   # 2
print(c())   # 3
```

Each call to the outer function creates an independent closure:

```fig
let a = counter()
let b = counter()
print(a())   # 1
print(b())   # 1
print(a())   # 2
```

---

## Recursion

Functions can call themselves. The function name is available inside its own body:

```fig
fn factorial(n) {
    if (n <= 1) { return 1 }
    return n * factorial(n - 1)
}

print(factorial(5))   # 120
```

```fig
fn fibonacci(n) {
    if (n <= 1) { return n }
    return fibonacci(n - 1) + fibonacci(n - 2)
}

print(fibonacci(10))   # 55
```

Maximum call depth is 200 (`FIG_MAX_DEPTH`).

---

## Scope

### Lexical scoping

Each function call creates a new scope. Variables declared with `let` are local to their block:

```fig
let x = "global"

fn test() {
    let x = "local"
    print(x)   # local
}

test()
print(x)   # global
```

### Accessing outer scope

Functions can read variables from enclosing scopes through closures:

```fig
let message = "Hello"

fn show() {
    print(message)
}

show()   # Hello
```

### Shadowing

A local variable can shadow an outer variable with the same name without warnings.

---

## Spread in Calls

The `...` operator expands a list into individual arguments:

```fig
fn add(a, b, c) { return a + b + c }

let args = [10, 20, 30]
print(add(...args))   # 60
```

The spread operand must be a list.

---

## Higher-Order Patterns

FigC's standard modules rely heavily on callbacks:

```fig
use arrays

let nums = [1, 2, 3, 4, 5]

let doubled = arrays.map(nums, fn(x) { return x * 2 })
print(doubled)   # [2, 4, 6, 8, 10]

let evens = arrays.filter(nums, fn(x) { return x % 2 == 0 })
print(evens)   # [2, 4]

let total = arrays.reduce(nums, 0, fn(acc, x) { return acc + x })
print(total)   # 15
```

---

## Docstrings

Document functions with `##` comments placed immediately before the definition:

```fig
## @param x int The value to double
## @return int The doubled value
fn double(x) {
    return x * 2
}
```

Tags:

| Tag       | Syntax                    | Purpose            |
|-----------|---------------------------|--------------------|
| `@param`  | `@param name type desc`   | Document parameter |
| `@return` | `@return type desc`       | Document return    |

Valid types: `int`, `float`, `string`, `bool`, `list`, `object`, `null`, `fn`, `any`.

Struct names (capitalized identifiers like `Point`, `User`) are also valid as types — both in `@return` and `@param`. When `@return` specifies a struct name, the checker infers the return type as an instance of that struct.

```fig
struct Point { x=0, y=0 }

## Creates a new point.
## @param px int X coordinate
## @param py int Y coordinate
## @return Point
fn make_point(px, py) {
    let p = Point()
    p.x = px
    p.y = py
    return p
}
```

The static checker validates that `@param` names match actual parameters and that types are valid. Docstrings are only supported on named functions.

---

## Static Checks

The compiler validates functions at compile time:

- Redeclaring a function in the same scope → error
- Conflicting with a struct, enum, or module name → specific error
- Shadowing a builtin function → warning
- Argument count mismatch at call site → error
- Unused functions and parameters → warning (use `_` to suppress)

---

## Limitations

- No arrow functions or lambda shorthand (`=>` is used for `match`)
- No generators or decorators
- No function overloading
- No named arguments at call site
- No tail-call optimization
- No implicit return of the last expression
