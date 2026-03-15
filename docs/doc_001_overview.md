# FigC — Language Overview

FigC is a dynamically-typed, interpreted programming language implemented in C. It features a clean, modern syntax inspired by Python, JavaScript, and Rust, with a tree-walk interpreter, static checker, built-in module system, async/await support, and an integrated LSP server.

```fig
print("Hello, Fig!")
```

---

## Types

FigC has the following primitive and composite types:

| Type     | Example                        | Notes                        |
|----------|--------------------------------|------------------------------|
| `int`    | `42`, `-5`, `1e9`              | 64-bit integer               |
| `float`  | `3.14`, `1.2e-3`              | 64-bit double                |
| `string` | `"hello"`, `'world'`          | Single or double quotes      |
| `bool`   | `true`, `false`               |                              |
| `null`   | `null`                        | Absence of value             |
| `list`   | `[1, 2, 3]`                   | Dynamic, heterogeneous       |
| `object` | `{name: "Fig", version: 1}`   | Key-value pairs              |
| `fn`     | `fn(x) { x * 2 }`            | First-class functions        |
| `struct` | `Ponto()`                     | User-defined structures      |
| `enum`   | `Color.Red`                   | Named constants              |

---

## Variables

Variables are declared with `let`. They are dynamically typed and can be reassigned.

```fig
let name = "Fig"
let age = 1
let active = true
let result           # defaults to null
```

---

## Operators

### Arithmetic

`+`, `-`, `*`, `/`, `%`

```fig
print(10 + 3)    # 13
print(10 / 3)    # 3.3333333333333335
print(10 % 3)    # 1
```

### Comparison

`==`, `!=`, `>`, `<`, `>=`, `<=`

### Logical

`&&`, `||`, `!` (short-circuit evaluation)

### Increment / Decrement

`++`, `--` (both prefix and postfix)

### Compound Assignment

`+=`, `-=`, `*=`, `/=`, `%=`

### Nullish Coalescing

`??` — returns the right-hand side if the left is `null`.

---

## Strings

Strings support both single and double quotes, escape sequences, and f-string interpolation.

```fig
let s = "Hello\nWorld"
let name = "Fig"
print(f"Language: {name}")        # Language: Fig
print(f"{10 + 20}")               # 30
```

### Escape sequences

`\n`, `\t`, `\"`, `\'`, `\\`, `\xHH` (hex), `\NNN` (octal), `\uHHHH` (unicode)

---

## Collections

### Lists

Dynamic, heterogeneous arrays with negative indexing and Python-style slicing.

```fig
let a = [1, 2, 3, 4, 5]
print(a[0])       # 1
print(a[-1])      # 5
print(a[1:3])     # [2, 3]
print(a[::2])     # [1, 3, 5]
```

### Objects

Key-value maps with dot or bracket access.

```fig
let config = {host: "localhost", port: 8080}
print(config.host)        # localhost
print(config["port"])     # 8080
config.debug = true       # add new property
```

---

## Control Flow

### if / elif / else

```fig
if (x > 0) {
    print("positive")
} elif (x == 0) {
    print("zero")
} else {
    print("negative")
}
```

### match

Pattern matching with multi-pattern support and expression form.

```fig
let result = match value {
    1, 2 => "low"
    3, 4 => "mid"
    _    => "other"
}
```

---

## Loops

### while / do-while

```fig
while (x > 0) {
    x--
}

do {
    x++
} while (x < 10)
```

### for (classic)

```fig
for (let i = 0; i < 10; i++) {
    print(i)
}
```

### for-in

```fig
for item in [1, 2, 3] {
    print(item)
}
```

### range / enumerate

```fig
for i in range(5) {
    print(i)               # 0, 1, 2, 3, 4
}

for [i, v] in enumerate(["a", "b"]) {
    print(f"{i}: {v}")     # 0: a, 1: b
}
```

`break` and `continue` are supported in all loop forms.

---

## Functions

First-class functions with default parameters, optional parameters, rest parameters, and closures.

```fig
fn add(a, b = 0) {
    return a + b
}

fn greet(name?) {
    print(name ?? "stranger")
}

fn sum(...nums) {
    # rest parameter
}
```

### Docstrings

Functions support `##` docstrings for documentation, with `@param` and `@return` tags.

```fig
## Adds two numbers.
## @param a int
## @param b int
## @return int
fn add(a, b) {
    return a + b
}
```

---

## Structs

User-defined types with fields, constructors, and methods.

```fig
struct Point {
    x = 0
    y = 0

    fn init(x, y) {
        this.x = x
        this.y = y
    }

    fn distance(other) {
        let dx = this.x - other.x
        let dy = this.y - other.y
        return (dx * dx + dy * dy)
    }
}

let p = Point(3, 4)
print(p.x)   # 3
```

---

## Enums

Named constant sets with automatic integer values starting from 0.

```fig
enum Color {
    Red,
    Green,
    Blue
}

let c = Color.Green
print(c)         # Color.Green
print(int(c))    # 1
```

---

## Modules

### Builtin Modules

FigC ships with 20 builtin modules:

| Module    | Description                          |
|-----------|--------------------------------------|
| `arrays`  | List/array manipulation              |
| `crypto`  | Hashing and encoding                 |
| `csv`     | CSV parsing and generation           |
| `date`    | Date and time operations             |
| `debug`   | Debugging utilities                  |
| `ffi`     | Foreign function interface (C libs)  |
| `figtest` | Testing framework                    |
| `http`    | HTTP client                          |
| `io`      | File and filesystem I/O              |
| `json`    | JSON parsing and serialization       |
| `math`    | Mathematical functions and constants |
| `objects` | Object manipulation utilities        |
| `path`    | File path operations                 |
| `regex`   | Regular expressions                  |
| `runtime` | Runtime inspection                   |
| `socket`  | TCP/UDP networking                   |
| `sqlite`  | SQLite database access               |
| `strings` | String manipulation                  |
| `system`  | System and process utilities         |
| `term`    | Terminal colors and formatting       |

```fig
use math
use json

print(math.sqrt(16))          # 4
print(json.stringify({a: 1})) # {"a":1}
```

### File Modules

Import local `.fig` files as modules.

```fig
use "./utils"

let result = utils.add(1, 2)
```

### Third-Party Packages

Install packages from GitHub and import them.

```sh
fig install carlos/log
```

```fig
use "carlos/log"

log.info("started")
```

---

## Destructuring

List and object destructuring with rest support.

```fig
let [a, b, ...rest] = [1, 2, 3, 4, 5]
print(rest)    # [3, 4, 5]

let {name, ...extras} = {name: "Fig", version: 1, fast: true}
print(extras)  # {version: 1, fast: true}
```

---

## Spread Operator

Spread lists and objects in literals and function calls.

```fig
let a = [1, 2, 3]
let b = [0, ...a, 4]       # [0, 1, 2, 3, 4]

let base = {x: 1}
let ext = {...base, y: 2}  # {x: 1, y: 2}

fn add(a, b, c) { return a + b + c }
print(add(...[10, 20, 30]))  # 60
```

---

## Async / Await

Async functions return futures. `await` resolves them.

```fig
async fn fetch_data(url) {
    let resp = await http.get(url)
    return resp.body
}

let data = await fetch_data("https://api.example.com")
```

### spawn / select

`spawn` runs async functions concurrently. `select` waits for the first result.

```fig
let f1 = spawn compute(10)
let f2 = spawn compute(20)

select {
    f1 => print("f1 done:", f1)
    f2 => print("f2 done:", f2)
}
```

---

## Error Handling

`try / onerror` blocks capture runtime errors.

```fig
let result = try {
    let x = 10 / 0
} onerror(e) {
    print("Error:", e.message)
    return -1
}
```

Errors are objects with `message` and `stack` fields. Use `throw` to raise custom errors.

---

## Builtin Functions

| Function       | Description                              |
|----------------|------------------------------------------|
| `print(...)`   | Print values to stdout                   |
| `range(n)`     | Generate `[0, 1, ..., n-1]`             |
| `enumerate(l)` | Generate `[[0, v0], [1, v1], ...]`       |
| `typeof(v)`    | Return type name as string               |
| `int(v)`       | Convert to integer                       |
| `float(v)`     | Convert to float                         |
| `string(v)`    | Convert to string                        |
| `str(v)`       | Alias for `string(v)`                    |
| `bool(v)`      | Convert to boolean                       |
| `parse_int(s)` | Parse string to int                      |
| `parse_float(s)` | Parse string to float                  |
| `parse_bool(s)` | Parse string to bool                    |
| `parse_string(v)` | Convert value to string              |
| `is_null(v)`   | Check if value is null                   |
| `is_int(v)`    | Check if value is int                    |
| `is_float(v)`  | Check if value is float                  |
| `is_string(v)` | Check if value is string                 |
| `is_bool(v)`   | Check if value is bool                   |
| `is_array(v)`  | Check if value is list                   |
| `is_object(v)` | Check if value is object                 |
| `is_fn(v)`     | Check if value is function               |
| `is_struct(v)` | Check if value is struct instance        |
| `default(v, d)` | Return `v` if not null, else `d`        |
| `panic(msg)`   | Terminate with error message             |
| `assert(cond, msg?)` | Assert condition, panic if false   |

---

## CLI

```
fig run <script.fig>     Run a script
fig run                  Run project (reads fig.toml)
fig init [path]          Initialize a new project
fig test                 Run tests (tests/*.fig, **/*_test.fig)
fig check <script.fig>   Static analysis check
fig install <user/pkg>   Install package from GitHub
fig remove <user/pkg>    Remove installed package
fig update <user/pkg>    Update package from GitHub
fig list                 List installed packages
fig list .               List project dependencies
fig register .           Register current project locally
fig lsp                  Start the LSP server
```

---

## Project Structure

A FigC project uses `fig.toml` for configuration:

```toml
[project]
name = 'my-app'
version = '1.0.0'
description = 'My project'
main = 'src/main.fig'

[authors]
name = 'Carlos'

[deps]
"carlos/log" = '1.0.0'

[native]
libs = ['./libs/mylib.so']
```

`fig init` generates this structure automatically.

---

## Tooling

- **Static Checker** — Runs before execution, catches type mismatches, unused variables, undeclared identifiers, and module errors.
- **LSP Server** — `fig lsp` provides diagnostics, completion, hover (with docstrings), document symbols, and goto definition.
- **Test Runner** — `fig test` discovers and runs `*_test.fig` files using the `figtest` module.

---

## Special Variables

| Variable      | Description                                      |
|---------------|--------------------------------------------------|
| `__pkg_dir`   | Absolute path to the project root (detected via `fig.toml` search upward, fallback to file directory) |
