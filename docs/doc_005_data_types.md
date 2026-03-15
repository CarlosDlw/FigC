# FigC — Data Types

FigC is dynamically typed. Every value has a runtime type that can be inspected with `typeof()`.

---

## Primitive Types

### int

64-bit signed integer.

```fig
let x = 42
let negative = -10
let big = 1e9
print(typeof(x))   # int
```

### float

64-bit double-precision floating point.

```fig
let pi = 3.14159
let small = 1.2e-3
print(typeof(pi))   # float
```

### string

Immutable text. Single or double quotes.

```fig
let s1 = "hello"
let s2 = 'world'
let s3 = f"result: {1 + 2}"   # f-string interpolation
print(typeof(s1))   # string
```

Strings support indexing (returns single-character strings):

```fig
let s = "FigC"
print(s[0])    # F
print(s[-1])   # C
```

### bool

`true` or `false`.

```fig
let active = true
let done = false
print(typeof(active))   # bool
```

### null

Absence of value. Default for uninitialized variables and missing object keys.

```fig
let x
print(x)           # null
print(typeof(x))   # null
```

---

## Composite Types

### list

Dynamic, heterogeneous arrays. Support positive and negative indexing, slicing, and nested access.

```fig
let nums = [1, 2, 3, 4, 5]
let mixed = [1, "two", true, null, 3.14]
let empty = []

print(nums[0])     # 1
print(nums[-1])    # 5

nums[1] = 99
print(nums)        # [1, 99, 3, 4, 5]
```

Nested lists:

```fig
let matrix = [[1, 2], [3, 4]]
print(matrix[0][1])   # 2
```

Slicing (Python-style with optional start, stop, step):

```fig
let a = [1, 2, 3, 4, 5]
print(a[1:3])     # [2, 3]
print(a[::2])     # [1, 3, 5]
print(a[::-1])    # [5, 4, 3, 2, 1]
```

### object

Key-value maps with string keys. Support dot and bracket access.

```fig
let user = {name: "Alice", age: 25, active: true}

print(user.name)       # Alice
print(user["age"])     # 25

user.age = 26          # modify
user.email = "a@b.c"   # add new property

print(user.phone)      # null (missing keys return null)
```

Nested objects:

```fig
let config = {
    db: {host: "localhost", port: 5432},
    cache: {enabled: true, ttl: 60}
}
print(config.db.host)   # localhost
```

Lists of objects:

```fig
let people = [
    {name: "Ana", age: 20},
    {name: "Bia", age: 30}
]
print(people[0].name)   # Ana
people[1].age = 31
```

### struct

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
print(p.x)             # 3
print(typeof(p))       # instance
print(typeof(Point))   # struct_def
```

- Fields declared with default values
- `init()` is the constructor, called automatically
- `this` references the current instance inside methods

### enum

Named constant sets with automatic integer values starting from 0.

```fig
enum Color {
    Red,
    Green,
    Blue
}

let c = Color.Green
print(c)             # Color.Green
print(int(c))        # 1
print(typeof(c))     # enum
```

Enum variants can have explicit values:

```fig
enum Status {
    OK = 200,
    NotFound = 404,
    Error = 500
}
```

Equality is by name, not by associated value:

```fig
print(Color.Red == Color.Red)     # true
print(Color.Red == Color.Blue)    # false
```

### function

Functions are first-class values — they can be assigned, passed, and returned.

```fig
fn add(a, b) { return a + b }

let op = add
print(op(1, 2))       # 3
print(typeof(op))      # function
```

Anonymous functions:

```fig
let double = fn(x) { return x * 2 }
print(double(5))   # 10
```

---

## Type Checking

### typeof(value)

Returns the type name as a string.

| Value          | `typeof()` result |
|----------------|-------------------|
| `42`           | `"int"`           |
| `3.14`         | `"float"`         |
| `"hello"`      | `"string"`        |
| `true`         | `"bool"`          |
| `null`         | `"null"`          |
| `[1, 2]`       | `"list"`          |
| `{a: 1}`       | `"object"`        |
| `fn() {}`      | `"function"`      |
| `Point(1, 2)`  | `"instance"`      |
| `Color.Red`    | `"enum"`          |
| `Point`        | `"struct_def"`    |

### Type predicates

| Function       | Checks for   |
|----------------|--------------|
| `is_null(v)`   | `null`       |
| `is_int(v)`    | `int`        |
| `is_float(v)`  | `float`      |
| `is_string(v)` | `string`     |
| `is_bool(v)`   | `bool`       |
| `is_array(v)`  | `list`       |
| `is_object(v)` | `object`     |
| `is_fn(v)`     | `function`   |
| `is_struct(v)` | `instance`   |

```fig
print(is_int(42))        # true
print(is_string(42))     # false
print(is_array([1, 2]))  # true
```

---

## Type Conversion

### Explicit conversion

| Function    | Behavior                                          |
|-------------|---------------------------------------------------|
| `int(v)`    | Convert to integer (truncates floats, parses strings) |
| `float(v)`  | Convert to float                                  |
| `string(v)` | Convert any value to its string representation    |
| `str(v)`    | Alias for `string(v)`                             |
| `bool(v)`   | Convert to boolean (see truthiness rules)         |

```fig
print(int(3.7))        # 3
print(int("42"))       # 42
print(float(10))       # 10.0
print(string(100))     # 100
print(bool(0))         # false
print(bool("hello"))   # true
```

### Safe parsing

These return `null` on failure instead of raising an error:

| Function         | Behavior                          |
|------------------|-----------------------------------|
| `parse_int(s)`   | Parse string to int, or `null`    |
| `parse_float(s)` | Parse string to float, or `null`  |
| `parse_bool(s)`  | Parse string to bool, or `null`   |
| `parse_string(v)`| Convert value to string           |

```fig
print(parse_int("42"))      # 42
print(parse_int("abc"))     # null
print(parse_float("3.14"))  # 3.14
```

---

## Truthiness

Values are evaluated as `true` or `false` in boolean contexts (if, while, `&&`, `||`, `!`).

**Falsy values:**

| Value     | Truthy? |
|-----------|---------|
| `false`   | no      |
| `null`    | no      |
| `0`       | no      |
| `0.0`     | no      |
| `""`      | no      |
| `[]`      | no      |
| `{}`      | no      |

Everything else is truthy — including all functions, struct instances, and enum values.

```fig
if ([1, 2, 3]) {
    print("truthy")   # truthy
}

if (!0) {
    print("zero is falsy")   # zero is falsy
}
```

---

## Default Value

The `default()` builtin returns the first argument if it's not null, otherwise the second:

```fig
let name = null
print(default(name, "anonymous"))   # anonymous
```

The `??` operator does the same inline:

```fig
let name = null
print(name ?? "anonymous")   # anonymous
```
