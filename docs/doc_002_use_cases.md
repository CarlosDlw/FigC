# FigC — Use Cases

Practical scenarios showing what FigC can do.

---

## Scripting & Automation

Run system commands, manipulate files, and automate tasks.

```fig
use system
use io
use path
use json

# Find all .fig files in a directory
let files = io.glob("src/**/*.fig")

for file in files {
    let name = path.basename(file)
    let size = io.fileSize(file)
    print(f"{name}: {size} bytes")
}

# Execute external commands
let result = system.exec("git status --short")
print(result)
```

---

## Data Processing

Parse, transform, and export structured data.

```fig
use csv
use json
use arrays

# Read CSV, process, and export as JSON
let data = csv.parseWithHeader("name,age\nAlice,30\nBob,25")

let adults = arrays.filter(data, fn(row) {
    return parse_int(row.age) >= 18
})

let output = json.stringify(adults)
io.writeFile("output.json", output)
```

---

## Database Applications

Full SQLite support with transactions and queries.

```fig
use sqlite

let db = sqlite.open("app.db")

sqlite.exec(db, "CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT, email TEXT)")

sqlite.begin(db)
sqlite.run(db, "INSERT INTO users (name, email) VALUES (?, ?)", "Alice", "alice@example.com")
sqlite.run(db, "INSERT INTO users (name, email) VALUES (?, ?)", "Bob", "bob@example.com")
sqlite.commit(db)

let users = sqlite.query(db, "SELECT * FROM users WHERE name LIKE ?", "A%")
for user in users {
    print(f"{user.name}: {user.email}")
}

sqlite.close(db)
```

---

## Networking

TCP/UDP servers and clients.

```fig
use socket

# TCP server
let server = socket.tcpServer("127.0.0.1", 8080)
let client = socket.accept(server)

let msg = socket.recv(client)
socket.send(client, "echo: " + msg)

socket.close(client)
socket.close(server)
```

```fig
use socket

# TCP client
let conn = socket.tcpConnect("127.0.0.1", 8080)
socket.send(conn, "hello")
let reply = socket.recv(conn)
print(reply)   # echo: hello
socket.close(conn)
```

---

## HTTP & APIs

HTTP client for consuming web services.

```fig
use http
use json

let resp = http.get("https://api.example.com/users")
let users = json.parse(resp.body)

for user in users {
    print(f"{user.name} — {user.email}")
}
```

---

## Cryptography & Security

Hashing, encoding, and token generation.

```fig
use crypto

let hash = crypto.sha256("my secret data")
print(hash)

let token = crypto.uuid()
print(token)   # e.g. 550e8400-e29b-41d4-a716-446655440000

let encoded = crypto.base64Encode("hello world")
let decoded = crypto.base64Decode(encoded)
print(decoded)   # hello world

# Password hashing
let key = crypto.pbkdf2("password", "salt", 100000, 32)
```

---

## Text Processing

String manipulation and regular expressions.

```fig
use strings
use regex

let text = "  Hello, World!  "
print(strings.trim(text))           # Hello, World!
print(strings.upper("figc"))        # FIGC
print(strings.reverse("abcd"))      # dcba

# Extract emails from text
let body = "Contact alice@mail.com or bob@mail.com"
let emails = regex.findAll(body, "[\\w.]+@[\\w.]+")
print(emails)   # [alice@mail.com, bob@mail.com]

# Replace patterns
let cleaned = regex.replaceAll("foo123bar456", "\\d+", "")
print(cleaned)   # foobar
```

---

## Async & Concurrency

Run tasks concurrently with async/await, spawn, and select.

```fig
# Sequential async
async fn fetch(url) {
    let resp = await http.get(url)
    return resp.body
}

# Concurrent with spawn
let f1 = spawn fetch("https://api.example.com/a")
let f2 = spawn fetch("https://api.example.com/b")

let a = await f1
let b = await f2

# Race with select
let f3 = spawn fetch("https://mirror1.example.com/data")
let f4 = spawn fetch("https://mirror2.example.com/data")

select {
    f3 => print("mirror1 won:", f3)
    f4 => print("mirror2 won:", f4)
}
```

---

## Testing

Built-in test framework with assertions and hooks.

```fig
use figtest

figtest.describe("math operations", fn() {
    figtest.test("addition", fn() {
        figtest.assertEq(1 + 1, 2)
    })

    figtest.test("division by zero", fn() {
        figtest.assertError(fn() {
            let x = 1 / 0
        })
    })
})

figtest.summary()
```

Run with `fig test` to discover and execute all `*_test.fig` files.

---

## FFI — Calling C Libraries

Load shared libraries and call native functions directly.

```fig
use ffi

let lib = ffi.open("libm.so.6")
let sqrt = ffi.func(lib, "sqrt", "double", ["double"])
print(sqrt(144.0))   # 12.0

let pow = ffi.func(lib, "pow", "double", ["double", "double"])
print(pow(2.0, 10.0))   # 1024.0

ffi.close(lib)
```

---

## File & Path Operations

Read, write, and navigate the filesystem.

```fig
use io
use path

# Read and write files
io.writeFile("config.txt", "debug=true\nport=8080")
let content = io.readFile("config.txt")
print(content)

# Directory operations
io.mkdir("output")
let files = io.listDir(".")
for f in files {
    print(f)
}

# Path manipulation
let p = path.join("src", "lib", "utils.fig")
print(path.dirname(p))    # src/lib
print(path.extname(p))    # .fig
print(path.stem(p))       # utils
```

---

## Date & Time

Temporal operations, formatting, and arithmetic.

```fig
use date

let now = date.now()
print(date.format(now, "%Y-%m-%d %H:%M:%S"))

let birthday = date.make(2000, 3, 15)
let age_days = date.diffDays(birthday, now)
print(f"Age in days: {age_days}")

print(date.isLeapYear(2024))   # true
print(date.daysInMonth(2, 2024))   # 29
```

---

## Modular Projects

Organize code into file modules and third-party packages.

```fig
# utils.fig
fn add(a, b) { return a + b }
let VERSION = "1.0.0"
```

```fig
# main.fig
use "./utils"
use "carlos/log"

print(utils.add(1, 2))   # 3
print(utils.VERSION)      # 1.0.0
log.info("started")
```

Manage dependencies with the CLI:

```sh
fig init                  # create fig.toml
fig install carlos/log    # install from GitHub
fig test                  # run tests
fig run                   # run project
```
