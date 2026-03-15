# FigC — Operators

Complete reference for all operators, precedence, and type interactions.

---

## Arithmetic

| Operator | Name           | Example       | Result  |
|----------|----------------|---------------|---------|
| `+`      | Addition       | `10 + 3`      | `13`    |
| `-`      | Subtraction    | `10 - 3`      | `7`     |
| `*`      | Multiplication | `10 * 3`      | `30`    |
| `/`      | Division       | `10 / 3`      | `3.3333333333333335` |
| `%`      | Modulo         | `10 % 3`      | `1`     |

### Type interactions

- **int op int** — returns `int` (except `/` which always returns `float`)
- **float op float** — returns `float`
- **int op float** (mixed) — promotes to `float`, returns `float`
- **Modulo with floats** — uses `fmod()`: `7.5 % 2.5` → `2.5`

### Division

Division always returns `float`, even between integers:

```fig
print(10 / 5)    # 2.0
print(10 / 3)    # 3.3333333333333335
```

Division and modulo by zero return `null` with a runtime error.

---

## String Concatenation

The `+` operator concatenates strings. The right operand is automatically converted to string:

```fig
print("Hello" + " " + "World")   # Hello World
print("Value: " + 42)            # Value: 42
print("Active: " + true)         # Active: true
```

---

## Comparison

| Operator | Name              | Example     | Result |
|----------|-------------------|-------------|--------|
| `==`     | Equal             | `10 == 10`  | `true` |
| `!=`     | Not equal         | `10 != 5`   | `true` |
| `>`      | Greater than      | `10 > 5`    | `true` |
| `<`      | Less than         | `10 < 5`    | `false`|
| `>=`     | Greater or equal  | `10 >= 10`  | `true` |
| `<=`     | Less or equal     | `5 <= 10`   | `true` |

### Equality rules

- Same type required — different types are always `!=`
- Primitives compared by value: `42 == 42` → `true`
- Strings compared by content: `"abc" == "abc"` → `true`
- Lists and objects compared by reference (not by content)
- Enums compared by enum name + variant name

```fig
print(1 == 1)           # true
print(1 == 1.0)         # false (different types)
print("abc" == "abc")   # true
print(null == null)     # true
```

### Ordering

`>`, `<`, `>=`, `<=` only work with numeric types (int, float). Mixed int/float comparison is supported.

---

## Logical

| Operator | Name | Example           | Result  |
|----------|------|-------------------|---------|
| `&&`     | AND  | `true && false`   | `false` |
| `\|\|`  | OR   | `false \|\| true` | `true`  |
| `!`      | NOT  | `!true`           | `false` |

### Short-circuit evaluation

- `&&` — if the left operand is falsy, returns `false` without evaluating the right
- `||` — if the left operand is truthy, returns `true` without evaluating the right

```fig
let x = null
x != null && x > 0    # safe: x > 0 not evaluated when x is null
```

Both `&&` and `||` return `bool`.

---

## Assignment

### Simple assignment

```fig
let x = 10
x = 20
```

### Compound assignment

| Operator | Equivalent    | Notes                        |
|----------|---------------|------------------------------|
| `+=`     | `x = x + val` | Also works with string concatenation |
| `-=`     | `x = x - val` | Numeric only                 |
| `*=`     | `x = x * val` | Numeric only                 |
| `/=`     | `x = x / val` | Numeric only, returns float  |
| `%=`     | `x = x % val` | Numeric only                 |

```fig
let x = 10
x += 5     # 15
x -= 3     # 12
x *= 2     # 24
x /= 4     # 6.0
x %= 5     # 1.0

let s = "hello"
s += " world"   # "hello world"
```

---

## Increment / Decrement

| Operator | Name      | Example  | Behavior            |
|----------|-----------|----------|---------------------|
| `++`     | Increment | `x++`   | Add 1 (or 1.0)     |
| `--`     | Decrement | `x--`   | Subtract 1 (or 1.0)|

Both prefix (`++x`) and postfix (`x++`) forms are supported. Works with `int` and `float`.

```fig
let i = 0
i++
print(i)   # 1
i--
print(i)   # 0
```

---

## Unary

| Operator | Name        | Example    | Result   |
|----------|-------------|------------|----------|
| `-`      | Negation    | `-10`      | `-10`    |
| `+`      | Unary plus  | `+10`      | `10`     |
| `!`      | Logical NOT | `!true`    | `false`  |

`-` and `+` require numeric operands. `!` works with any type and uses truthiness rules.

```fig
print(-42)       # -42
print(-3.14)     # -3.14
print(!null)     # true
print(!0)        # true
print(!"hello")  # false
```

---

## Nullish Coalescing

`??` returns the right operand only if the left is `null`. Unlike `||`, it does not trigger on other falsy values.

```fig
print(null ?? 42)     # 42
print(0 ?? 42)        # 0  (0 is not null)
print(false ?? 42)    # false
print("" ?? 42)       # ""
```

---

## Ternary Conditional

```fig
condition ? value_if_true : value_if_false
```

```fig
let status = age >= 18 ? "adult" : "minor"
let label = is_null(x) ? "none" : string(x)
```

---

## Spread

`...` expands lists and objects in various contexts.

In list literals:

```fig
let a = [1, 2]
let b = [0, ...a, 3]     # [0, 1, 2, 3]
```

In object literals:

```fig
let base = {x: 1}
let ext = {...base, y: 2}   # {x: 1, y: 2}
```

In function calls:

```fig
let args = [10, 20, 30]
fn add(a, b, c) { return a + b + c }
print(add(...args))   # 60
```

In destructuring (rest):

```fig
let [first, ...rest] = [1, 2, 3, 4]
print(rest)   # [2, 3, 4]
```

---

## Match Arrow

`=>` separates patterns from their values in `match` expressions:

```fig
let result = match x {
    1 => "one"
    2 => "two"
    _ => "other"
}
```

---

## Bitwise Operators

FigC does not support bitwise operators (`&`, `|`, `^`, `~`, `<<`, `>>`).

---

## Operator Precedence

From lowest to highest:

| Precedence | Operators               | Associativity |
|------------|-------------------------|---------------|
| 1 (lowest) | `? :`                   | Right         |
| 2          | `??`                    | Left          |
| 3          | `\|\|`                  | Left          |
| 4          | `&&`                    | Left          |
| 5          | `==`, `!=`              | Left          |
| 6          | `<`, `>`, `<=`, `>=`    | Left          |
| 7          | `+`, `-`                | Left          |
| 8          | `*`, `/`, `%`           | Left          |
| 9          | `!`, `-` (unary), `+` (unary) | Right    |
| 10 (highest) | `()`, `[]`, `.`, `++`, `--` | Left    |

```fig
print(2 + 3 * 4)            # 14  (multiplication first)
print(true || false && false) # true  (&& binds tighter)
```

Use parentheses to override precedence:

```fig
print((2 + 3) * 4)   # 20
```

---

## Runtime Errors

| Error                                    | Cause                      |
|------------------------------------------|----------------------------|
| `division by zero`                       | `/` or `%` with 0         |
| `arithmetic requires numeric operands`   | Math op on non-numeric     |
| `cannot negate non-numeric value`        | `-` on non-numeric         |
| `++/-- requires numeric value`           | `++`/`--` on non-numeric   |
