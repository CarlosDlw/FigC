# FigC — Basic Syntax

Fundamentals of program structure, naming conventions, and comments.

---

## Program Structure

FigC programs are plain `.fig` text files. There is no `main` function — all top-level statements execute sequentially from top to bottom.

```fig
let name = "FigC"
let version = 1

print(f"{name} v{version}")   # FigC v1
```

### Valid top-level statements

Any statement is valid at the top level:

```fig
# Declarations
let x = 10
fn add(a, b) { return a + b }
struct Point { x = 0; y = 0 }
enum Color { Red, Green, Blue }

# Imports
use math
use "./utils"

# Control flow
if (x > 0) {
    print("positive")
}

# Expressions
print(add(1, 2))
```

### Running a program

```sh
fig run script.fig
```

Or, for a project with `fig.toml`:

```sh
fig run
```

---

## Statements and Newlines

Statements are separated by **newlines** — not semicolons. Using `;` produces a warning.

```fig
let a = 10
let b = 20
print(a + b)   # 30
```

```fig
# Warning: unnecessary ';' — FigC uses newlines as statement separators
let x = 1;
```

Multiple blank lines between statements are allowed and ignored.

---

## Code Blocks

Blocks are delimited by `{ }` braces. Each block creates a new scope.

```fig
if (true) {
    let inner = 42
    print(inner)   # 42
}
# inner is not accessible here
```

---

## Comments

### Single-line comments

Use `#` — everything after it until the end of the line is ignored.

```fig
# This is a comment
let x = 10   # inline comment
```

### Docstrings

Use `##` to attach documentation to the next declaration. Docstrings support `@param`, `@return`, `@type`, and `@ignore_unused` tags.

```fig
## Adds two numbers.
## @param a int — first operand
## @param b int — second operand
## @return int
fn add(a, b) {
    return a + b
}

## @return Point
fn origin() {
    return Point()
}

## @type string
let VERSION = "1.0.0"
```

Docstrings are used by the LSP server for hover information and completions.

---

## Identifiers

Identifiers must start with a letter (`a-z`, `A-Z`) or underscore (`_`), followed by any combination of letters, digits (`0-9`), and underscores.

```
myVar       ✓
_private    ✓
value123    ✓
MAX_SIZE    ✓
3invalid    ✗ (starts with digit)
my-var      ✗ (contains hyphen)
```

Maximum length: 256 characters. Identifiers are case-sensitive (`name` and `Name` are different).

---

## Naming Conventions

| Element     | Style           | Example                 |
|-------------|-----------------|-------------------------|
| Variables   | `snake_case`    | `let user_name = "Fig"` |
| Functions   | `snake_case`    | `fn get_value() { }`    |
| Structs     | `PascalCase`    | `struct MyPoint { }`    |
| Enums       | `PascalCase`    | `enum Color { }`        |
| Enum values | `PascalCase`    | `Color.DarkRed`         |
| Constants   | `UPPER_SNAKE`   | `let MAX_SIZE = 100`    |
| Modules     | `snake_case`    | `use math`              |

---

## Keywords

FigC reserves the following words — they cannot be used as identifiers:

| Category        | Keywords                                             |
|-----------------|------------------------------------------------------|
| Declarations    | `let`, `fn`, `struct`, `enum`, `use`                 |
| Literals        | `true`, `false`, `null`                              |
| Control flow    | `if`, `elif`, `else`, `match`                        |
| Loops           | `while`, `do`, `for`, `in`, `break`, `continue`     |
| Functions       | `return`, `this`                                     |
| Async           | `async`, `await`, `spawn`, `select`                  |
| Error handling  | `try`, `onerror`, `throw`                            |

---

## Operators

| Category    | Operators                        |
|-------------|----------------------------------|
| Arithmetic  | `+`, `-`, `*`, `/`, `%`         |
| Comparison  | `==`, `!=`, `>`, `<`, `>=`, `<=`|
| Logical     | `&&`, `\|\|`, `!`               |
| Assignment  | `=`, `+=`, `-=`, `*=`, `/=`, `%=` |
| Increment   | `++`, `--`                       |
| Nullish     | `??`                             |
| Spread      | `...`                            |
| Match arrow | `=>`                             |

---

## Strings

Both single and double quotes are supported. Strings support escape sequences and f-string interpolation.

```fig
let s1 = "hello"
let s2 = 'world'
let s3 = f"result: {1 + 2}"   # result: 3
```

### Escape sequences

| Escape  | Meaning              |
|---------|----------------------|
| `\n`    | Newline              |
| `\t`    | Tab                  |
| `\\`    | Backslash            |
| `\"`    | Double quote         |
| `\'`    | Single quote         |
| `\xHH`  | Hex byte            |
| `\NNN`  | Octal byte          |
| `\uHHHH`| Unicode codepoint   |

---

## Minimal Program

The simplest valid FigC program:

```fig
print("Hello, World!")
```
