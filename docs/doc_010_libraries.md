# FigC — Libraries and Packages

Complete reference for the standard library, file modules, and the package manager.

---

## Importing Modules

All imports use the `use` keyword. FigC supports three kinds of modules:

| Kind         | Syntax                    | Example                 |
|--------------|---------------------------|-------------------------|
| Builtin      | `use name`                | `use math`              |
| File module  | `use "./path"`            | `use "./modules/utils"` |
| Third-party  | `use "author/package"`    | `use "carlos/mylib"`    |

After import, access the module through dot notation:

```fig
use math
print(math.sqrt(16))   # 4.0
```

There is no aliasing — the module name is always its original identifier.

---

## Standard Library

FigC ships with 20 builtin modules. No installation required.

| Module    | Functions | Description                                      |
|-----------|-----------|--------------------------------------------------|
| `arrays`  | 40        | List manipulation — map, filter, reduce, sort, push, pop, slice, zip, chunk, unique |
| `crypto`  | 15        | Hashing and encoding — md5, sha256, sha512, hmac, base64, hex, uuid, pbkdf2 |
| `csv`     | 8         | CSV parsing and generation (RFC 4180)             |
| `date`    | 25        | Date and time — now, today, format, parse, addDays, diff, isLeapYear |
| `debug`   | 21        | Debugging — inspect, dump, log levels, timers, sleep, snapshots |
| `ffi`     | 39        | Foreign Function Interface — dlopen, memory, type read/write, callbacks |
| `figtest` | 23        | Test framework — test, describe, assertions, beforeEach/afterEach |
| `http`    | 17        | HTTP client — get, post, put, patch, delete, URL encoding |
| `io`      | 27        | File I/O — read, write, directories, glob, input, temp files |
| `json`    | 2         | JSON parse and stringify                          |
| `math`    | 88        | Math — trig, stats, random, base conversion, constants (PI, E, TAU, INF) |
| `objects` | 36        | Object manipulation — keys, values, merge, pick, omit, deepCopy, freeze |
| `path`    | 24        | Path utilities — join, resolve, normalize, basename, dirname, glob |
| `regex`   | 11        | Regular expressions — test, find, findAll, replace, split |
| `runtime` | 12        | Runtime info — version, platform, arch, env, exit, pid, clock |
| `socket`  | 16        | Networking — TCP connect/server, UDP, send, recv   |
| `sqlite`  | 28        | SQLite database — open, exec, query, prepare, transactions, backup |
| `strings` | 24        | String manipulation — upper, lower, trim, split, replace, pad |
| `system`  | 16        | OS interaction — exec, which, user, cpuCount, totalMem, kill |
| `term`    | 71        | Terminal UI — raw mode, cursor, ANSI/RGB colors, keyboard, mouse |

### Usage

```fig
use arrays
use math
use strings

let nums = [3, 1, 4, 1, 5]
let sorted = arrays.sort(nums)         # [1, 1, 3, 4, 5]
let unique = arrays.unique(sorted)     # [1, 3, 4, 5]

print(math.PI)                         # 3.141592653589793
print(math.sqrt(144))                  # 12.0

print(strings.upper("hello"))          # HELLO
print(strings.trim("  hi  "))          # hi
```

### Static validation

The checker validates module usage at compile time:

- Unknown module name → error: `"unknown module 'X'"`
- Unknown function in module → error
- Wrong argument count → error
- Module imported but never used → warning
- Duplicate import → warning

---

## File Modules

Create reusable code in separate `.fig` files. Import with a relative path (without the `.fig` extension):

```fig
use "./modules/utils"
use "../shared/helpers"
```

### Creating a module

Every top-level declaration (`fn`, `let`, `struct`, `enum`) is automatically exported. There is no explicit export mechanism.

```fig
# modules/utils.fig

fn add(x, y) {
    return x + y
}

fn double(x) {
    return x * 2
}

let PI = 3.14159
```

### Using the module

```fig
use "./modules/utils"

print(utils.add(10, 20))   # 30
print(utils.double(5))     # 10
print(utils.PI)            # 3.14159
```

The namespace is derived from the file basename. `"./modules/utils"` becomes `utils`.

### Transitive imports

Modules can import other modules:

```fig
# modules/advanced.fig
use "./math_ext"

fn sum_of_squares(a, b) {
    return math_ext.square(a) + math_ext.square(b)
}
```

```fig
# main.fig
use "./modules/advanced"
print(advanced.sum_of_squares(3, 4))   # 25
```

### Module isolation

Each file module executes in its own isolated state. Top-level variables in the module do not leak into the importer's scope.

### Circular imports

Circular dependencies are detected and rejected:

```fig
# a.fig: use "./b"
# b.fig: use "./a"
# Error: circular import detected
```

### Caching

Modules are loaded once and cached. Importing the same module from multiple files reuses the cached result.

---

## Package Manager

FigC includes a built-in package manager that installs packages from GitHub.

### Project setup

Initialize a new project:

```bash
fig init myproject
```

Creates:

```
myproject/
├── fig.toml
└── src/
    └── main.fig
```

### fig.toml

The project manifest:

```toml
[project]
name = 'myproject'
version = '0.1.0'
description = 'A FigC project'
main = 'src/main.fig'

[authors]
name = 'Carlos'

[deps]
"author/package" = '0.1.0'
```

### Installing packages

```bash
fig install author/package
```

This:

1. Clones the repository from GitHub (`git clone --depth 1`)
2. Reads the package's `fig.toml` for its dependencies
3. Installs dependencies recursively
4. Copies the package to `~/.fig/libs/author/package/`
5. Registers it in `~/.fig/registry.json`
6. Adds the dependency to the local `fig.toml`

### Using third-party packages

```fig
use "author/package"

package.some_function()
```

The namespace is derived from the package name (after `/`), with hyphens converted to underscores:

```fig
use "carlos/my-lib"
my_lib.hello()
```

If not installed, the error message includes the install command:

```
package 'author/package' not installed
  run: fig install author/package
```

### Managing packages

| Command                    | Description                          |
|----------------------------|--------------------------------------|
| `fig install author/pkg`   | Install a package from GitHub        |
| `fig remove author/pkg`    | Remove a package (checks dependents) |
| `fig update author/pkg`    | Re-clone and update from GitHub      |
| `fig list`                 | List all globally installed packages |
| `fig list .`               | List project dependencies with status |
| `fig register .`           | Register current project as local package |
| `fig init [path]`          | Create a new project structure       |

### Removing packages

```bash
fig remove author/package
```

Checks if other installed packages depend on it before removing. Refuses removal if dependents exist.

### Updating packages

```bash
fig update author/package
```

Re-clones from GitHub and replaces the local copy if versions differ. Only works for GitHub-sourced packages (not local).

### Local packages

Register the current project as a locally available package:

```bash
fig register .
```

This makes the project importable by other local projects without going through GitHub.

### Listing dependencies

```bash
fig list .
```

Shows project dependencies from `fig.toml` with their installation status (`✓` installed, `✗` missing).

---

## Package Storage

```
~/.fig/
├── registry.json               # metadata for all installed packages
└── libs/
    └── author/
        └── package/
            ├── fig.toml
            └── src/
                └── main.fig    # entry point
```

The `registry.json` tracks each package's author, version, description, entry point, source (github or local), path, and dependencies.

---

## Special Variables

- `__pkg_dir` — injected into third-party package modules, pointing to the package root directory. Useful for accessing package resources.

---

## Limits

| Limit                | Value |
|----------------------|-------|
| Cached modules       | 64    |
| Registry entries     | 256   |
| Dependencies per package | 64 |
