# FigC — Concurrency

Complete reference for async/await, spawn, select, and cooperative scheduling.

---

## Model

FigC uses **cooperative coroutines** on a single thread. There are no OS threads or preemptive scheduling. Each async task runs in a coroutine (64KB stack) managed by an internal event loop. Tasks yield control at `await` points.

This means:

- No race conditions or data corruption
- No mutexes, locks, or synchronization primitives needed
- Tasks must cooperate — a CPU-bound loop without `await` blocks everything

---

## async fn

Declare an asynchronous function with `async fn`:

```fig
async fn compute(x) {
    return x * 2
}
```

Calling an async function does **not** execute it immediately. It returns a **future** in the `pending` state:

```fig
let f = compute(21)
print(f)   # <future pending>
```

Execution starts only when the future is awaited, spawned, or selected.

---

## await

`await` starts a future (if pending) and waits for its result:

```fig
let result = await compute(10)
print(result)   # 20
```

If the operand is not a future, `await` returns it as-is:

```fig
let x = await 42
print(x)   # 42
```

### Chaining

Async functions can await other async functions:

```fig
async fn double(x) { return x * 2 }

async fn add_doubled(x, y) {
    let dx = await double(x)
    let dy = await double(y)
    return dx + dy
}

print(await add_doubled(3, 4))   # 14
```

### Top-level await

`await` at the top level is allowed — the top level is an implicit async context:

```fig
let result = await compute(5)
print(result)   # 10
```

### Error handling

If an async function fails, the future is rejected. Awaiting a rejected future produces a runtime error:

```fig
async fn fail() { throw("oops") }

try {
    await fail()
} onerror(e) {
    print(e.message)   # oops
}
```

Awaiting a cancelled future also produces a runtime error.

---

## spawn

`spawn` creates a future and **starts execution immediately**, without waiting for the result. This is how you run tasks in parallel.

### Spawning a function call

```fig
async fn double(x) { return x * 2 }
async fn triple(x) { return x * 3 }

let f1 = spawn double(10)   # starts immediately
let f2 = spawn triple(10)   # starts immediately

let r1 = await f1   # 20
let r2 = await f2   # 30
```

### Spawning a block

`spawn { ... }` creates and starts an anonymous async task:

```fig
let f = spawn {
    let a = 5
    return a + 10
}

print(await f)   # 15
```

Spawn blocks capture variables from the enclosing scope by copy:

```fig
let base = 100
let f = spawn { return base + 42 }
print(await f)   # 142
```

### Parallel execution

Launch multiple tasks and collect results:

```fig
async fn compute(x) { return x * x }

let f1 = spawn compute(2)
let f2 = spawn compute(3)
let f3 = spawn compute(4)

let results = [await f1, await f2, await f3]
print(results)   # [4, 9, 16]
```

---

## select

`select` races multiple futures and takes the result of whichever finishes first. Losing futures are cancelled.

```fig
async fn fast() { return "quick" }
async fn slow() { return "delayed" }

select {
    let winner = await fast()
    let other = await slow()
}
```

After `select`:

- The winning branch variable holds the resolved value
- Losing branch variables are set to `null`

### Rules

- Each branch must follow the pattern `let name = await expr`
- At least one branch is required
- `select` can only be used inside an async function or at the top level

---

## Futures

A future represents the eventual result of an async computation.

### States

| State       | Description                          |
|-------------|--------------------------------------|
| `pending`   | Created but not started              |
| `running`   | Coroutine is executing               |
| `resolved`  | Completed successfully with a value  |
| `rejected`  | Completed with an error              |
| `cancelled` | Cancelled (e.g., by select)          |

### Lazy execution

Futures are **lazy** — calling an async function creates a pending future. Execution begins only through:

- `await` — starts and waits
- `spawn` — starts immediately, returns the future
- `select` — starts all branches, races them

```fig
async fn work() { return 42 }

let f = work()       # pending — nothing runs yet
let g = spawn work() # running — started immediately
let r = await f      # starts f, waits for result
```

---

## Patterns

### Sequential pipeline

```fig
async fn step1(x) { return x + 1 }
async fn step2(x) { return x * 2 }

async fn pipeline(x) {
    let a = await step1(x)
    let b = await step2(a)
    return b
}

print(await pipeline(5))   # 12
```

### Fan-out / fan-in

```fig
async fn compute(x) { return x * x }

let t1 = spawn compute(1)
let t2 = spawn compute(2)
let t3 = spawn compute(3)
let t4 = spawn compute(4)
let t5 = spawn compute(5)

let total = await t1 + await t2 + await t3 + await t4 + await t5
print(total)   # 55
```

### First-to-finish

```fig
async fn source_a() { return "from A" }
async fn source_b() { return "from B" }

select {
    let a = await source_a()
    let b = await source_b()
}
# whichever finishes first wins; the other is cancelled
```

---

## Variable Capture

Async tasks receive **copies** of variables from the parent scope, not references. Modifications inside a task do not affect the parent:

```fig
let x = 10
let f = spawn {
    x = 99
    return x
}
print(await f)   # 99
print(x)         # 10 (unchanged)
```

---

## Limitations

- **Single-threaded** — all concurrency is cooperative, not parallel on multiple CPU cores
- **No channels** — no built-in mechanism for communication between tasks
- **No mutexes or locks** — unnecessary since there is no shared mutable state
- **No select timeout** — no built-in timeout branch
- **No select default** — no non-blocking default branch
- **No async iterators or generators**
- **Errors in async** — produce a rejected future with a generic message; the original error details may be lost in the future value
