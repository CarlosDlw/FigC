# FigC — Development Tools

Complete reference for debugging, testing, static analysis, and IDE support.

---

## Debugging

The `debug` module provides runtime inspection, logging, timing, and snapshots.

```fig
use debug
```

### Inspection

| Function            | Returns  | Description                                              |
|---------------------|----------|----------------------------------------------------------|
| `debug.inspect(v)`  | `string` | Typed representation: `"int: 42"`, `"string(5): \"hello\""` |
| `debug.dump(...v)`  | `null`   | Prints to stderr: `[DUMP] type: value \| type: value`    |
| `debug.keys(obj)`   | `list`   | Keys of an object or fields of a struct instance         |
| `debug.values(obj)` | `list`   | Values of an object or fields of a struct instance       |
| `debug.size(v)`     | `int`    | Length of string/list/object, `-1` for other types       |

```fig
use debug

let data = {name: "Alice", age: 30}
print(debug.inspect(data))   # object(2): {name: Alice, ...}
debug.dump(42, "hello")      # [DUMP] int: 42 | string: hello
print(debug.keys(data))      # ["name", "age"]
```

### Logging

Four levels: `TRACE` < `INFO` < `WARN` < `ERROR`. Output goes to stderr with format `[LEVEL HH:MM:SS] message`.

| Function              | Level   |
|-----------------------|---------|
| `debug.trace(...)`    | TRACE   |
| `debug.info(...)`     | INFO    |
| `debug.warn(...)`     | WARN    |
| `debug.error(...)`    | ERROR   |
| `debug.log(level, ...)`| Custom |

```fig
use debug

debug.setLevel("WARN")      # suppress TRACE and INFO
debug.info("hidden")        # not printed
debug.warn("visible")       # [WARN 14:30:00] visible
debug.error("problem!")     # [ERROR 14:30:00] problem!
```

`debug.setLevel(level)` sets the minimum level. Messages below it are suppressed.

### Timers

| Function                | Returns  | Description                       |
|-------------------------|----------|-----------------------------------|
| `debug.timerStart(label?)` | `string` | Start a timer (default: `"default"`) |
| `debug.timerStop(label?)`  | `float`  | Stop and return milliseconds      |
| `debug.elapsed(label?)`    | `float`  | Read milliseconds without stopping |
| `debug.sleep(ms)`          | `null`   | Pause execution for `ms` milliseconds |

```fig
use debug

debug.timerStart("load")
# ... work ...
let ms = debug.timerStop("load")
print("Took " + ms + "ms")
```

Up to 64 simultaneous timers.

### Snapshots

Capture values at specific points for later inspection:

| Function                      | Description                                    |
|-------------------------------|------------------------------------------------|
| `debug.snapshot(label, value)` | Save a copy with label and timestamp          |
| `debug.snapshots()`           | Get all snapshots as `[{label, value, timestamp}]` |
| `debug.clearSnapshots()`      | Clear all snapshots                           |

```fig
use debug

let x = 10
debug.snapshot("before", x)
x = 20
debug.snapshot("after", x)

let snaps = debug.snapshots()
print(snaps)   # [{label: "before", value: 10, ...}, {label: "after", value: 20, ...}]
```

Up to 256 snapshots.

### Counters

| Function                    | Returns | Description                     |
|-----------------------------|---------|---------------------------------|
| `debug.count(label?)`       | `int`   | Increment and return counter    |
| `debug.countGet(label?)`    | `int`   | Read current value (0 if unset) |
| `debug.countReset(label?)`  | `null`  | Reset counter to 0              |

```fig
use debug

debug.count("calls")   # 1
debug.count("calls")   # 2
debug.count("calls")   # 3
print(debug.countGet("calls"))   # 3
```

Up to 64 counters.

---

## Testing

The `figtest` module provides a full test framework with assertions, hooks, and reporting.

### Running tests

```bash
fig test                   # discover and run all tests
fig test tests/my_test.fig # run a specific test file
```

Test discovery finds:

- All `.fig` files in the `tests/` directory
- Any file matching `*_test.fig` recursively

### Writing tests

```fig
use figtest

figtest.test("addition", fn() {
    figtest.assertEq(1 + 1, 2)
})

figtest.test("string concat", fn() {
    figtest.assertEq("a" + "b", "ab")
})

figtest.summary()
```

### Grouping with describe

```fig
use figtest

figtest.describe("Math", fn() {
    figtest.test("add", fn() {
        figtest.assertEq(2 + 3, 5)
    })

    figtest.test("multiply", fn() {
        figtest.assertEq(2 * 3, 6)
    })
})

figtest.summary()
```

Groups can be nested.

### Assertions

| Function                               | Description                                         |
|----------------------------------------|-----------------------------------------------------|
| `assert(cond, msg?)`                   | Fail if `cond` is falsy                             |
| `assertEq(a, b, msg?)`                | Fail if `a != b` (deep comparison)                  |
| `assertNeq(a, b, msg?)`               | Fail if `a == b`                                    |
| `assertError(fn, msg?)`               | Fail if `fn()` does not throw                       |
| `assertNoError(fn, msg?)`             | Fail if `fn()` throws                               |
| `assertNear(a, b, epsilon, msg?)`     | Fail if `\|a - b\| > epsilon` (float comparison)     |
| `assertContains(container, item, msg?)` | Works with lists (element) and strings (substring) |
| `assertType(val, typeName, msg?)`     | Fail if `typeof(val) != typeName`                   |
| `assertLength(val, len, msg?)`        | Works with lists, strings, and objects               |

```fig
use figtest

figtest.test("assertions", fn() {
    figtest.assertEq(1 + 1, 2)
    figtest.assertNeq("a", "b")
    figtest.assertNear(0.1 + 0.2, 0.3, 0.001)
    figtest.assertContains([1, 2, 3], 2)
    figtest.assertContains("hello world", "world")
    figtest.assertType(42, "int")
    figtest.assertLength([1, 2, 3], 3)
    figtest.assertError(fn() { throw("fail") })
    figtest.assertNoError(fn() { return 1 })
})
```

Valid type names for `assertType`: `"int"`, `"float"`, `"string"`, `"bool"`, `"null"`, `"list"`, `"object"`, `"function"`, `"struct"`, `"instance"`, `"enum"`, `"native_fn"`, `"future"`.

### Hooks

| Function              | When                       |
|-----------------------|----------------------------|
| `beforeEach(fn)`      | Before each test           |
| `afterEach(fn)`       | After each test            |
| `beforeAll(fn)`       | Before all tests           |
| `afterAll(fn)`        | After all tests            |

Multiple hooks of the same type are supported (up to 16 each).

```fig
use figtest

let state = {count: 0}

figtest.beforeEach(fn() {
    state.count = 0
})

figtest.test("starts at zero", fn() {
    figtest.assertEq(state.count, 0)
})
```

### skip and only

```fig
use figtest

figtest.skip("not ready yet", fn() {
    # this test is registered but not executed
})

figtest.only("focus on this", fn() {
    # when only() is used, regular test() calls are skipped
    figtest.assert(true)
})
```

### Reporting

`figtest.summary()` prints a formatted report:

```
  ✓ addition
  ✓ Math > add
  ✓ Math > multiply
  ○ not ready yet
  ✗ broken test (assertEq failed: expected 5, got 4)

Results: 5 total, 3 passed, 1 failed, 1 skipped
```

Query functions:

| Function             | Returns                  |
|----------------------|--------------------------|
| `figtest.count()`    | Total tests registered   |
| `figtest.passed()`   | Number that passed       |
| `figtest.failed()`   | Number that failed       |
| `figtest.skipped()`  | Number skipped           |
| `figtest.reset()`    | Clear all tests and hooks |

---

## Static Checker

FigC includes a built-in static checker that runs before execution. It acts as a linter, catching errors and warnings at compile time.

### Running the checker

```bash
fig check script.fig
```

The checker also runs automatically before `fig run`.

### What it checks

**Errors (block execution):**

- Undeclared variables
- Unknown modules or module members
- Duplicate parameters
- Wrong argument count for functions and builtins
- `return` outside of a function
- `break` / `continue` outside of a loop
- `await` outside of an async function
- `this` outside of a struct method
- Duplicate keys in object literals

**Warnings (reported but do not block):**

- Unused variables, functions, parameters, and modules
- Variable used before initialization
- Literal division by zero
- Operations with `null`
- Dot access on primitive types
- Indexing non-indexable types
- Docstring parameter/type mismatches

### Suppressing warnings

Use `## @ignore_unused` as a docstring to suppress unused warnings:

```fig
## @ignore_unused
let config = load_config()
```

Name a parameter `_` to suppress its unused warning:

```fig
fn handler(_, response) {
    print(response)
}
```

### Output format

```
✓ script.fig: no errors
⚠ script.fig: 3 warning(s)
```

Errors include source context with a caret:

```
  error in script.fig:10:5
    |
 10 | let x = unknown_var
    |         ^
  undefined variable 'unknown_var'
```

### Cross-file validation

For file modules (`use "./path"`), the checker recursively parses imported files and validates function signatures, argument counts, and types across module boundaries.

---

## IDE Support

### VS Code Extension

The `figc-lang` extension provides:

- **Syntax highlighting** via TextMate grammar
- **Diagnostics** — errors and warnings inline
- **Completion** — module functions, builtins, keywords
- **Hover** — function signatures and documentation
- **Document Symbols** — outline of functions, structs, enums, variables
- **Go to Definition** — jump to function and variable declarations
- **Restart command** — "FigC: Restart Language Server"

Configuration:

| Setting                | Default  | Description                        |
|------------------------|----------|------------------------------------|
| `figc.executablePath`  | `"fig"`  | Path to the `fig` executable       |
| `figc.trace.server`    | `"off"`  | LSP trace level: off, messages, verbose |

### LSP Server

Start manually with:

```bash
fig lsp
```

Communicates via JSON-RPC 2.0 over stdin/stdout. Supports up to 64 simultaneously open documents. Provides cross-file analysis to update diagnostics when related files change.

---

## CLI Reference

| Command                  | Description                            |
|--------------------------|----------------------------------------|
| `fig run <script.fig>`   | Execute a script                       |
| `fig run`                | Execute project (reads `fig.toml`)     |
| `fig test`               | Discover and run all tests             |
| `fig test <file.fig>`    | Run a specific test file               |
| `fig check <file.fig>`   | Check for errors without executing     |
| `fig init [path]`        | Create a new project structure         |
| `fig install <user/pkg>` | Install a package from GitHub          |
| `fig remove <user/pkg>`  | Remove an installed package            |
| `fig update <user/pkg>`  | Update a package from GitHub           |
| `fig list`               | List all installed packages            |
| `fig list .`             | List project dependencies              |
| `fig register .`         | Register current project as local package |
| `fig lsp`                | Start the LSP server                   |
