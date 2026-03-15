# FigC — Input / Output

Complete reference for standard I/O, file operations, and serialization.

---

## Standard Output

### print

`print` is the only global I/O builtin. It writes to stdout with a tab separator between arguments and a trailing newline:

```fig
print("Hello")             # Hello
print("a", "b", "c")      # a	b	c
print(42, true, null)      # 42	true	null
```

Spread expands a list into individual arguments:

```fig
let items = [1, 2, 3]
print(...items)   # 1	2	3
```

There is no `println`, `printf`, or `eprint`. Use `debug.error()` from the `debug` module to write to stderr.

---

## Standard Input

Reading from stdin requires the `io` module:

```fig
use io

let name = io.input("Enter your name: ")
print("Hello, " + name)
```

`io.input(prompt?)` displays the optional prompt, then reads one line from stdin (up to 8192 characters). Trailing newline characters are removed. Returns an empty string on EOF.

---

## File I/O

All file operations are in the `io` module (`use io`).

### Reading files

| Function         | Signature              | Returns              |
|------------------|------------------------|----------------------|
| `io.readFile`    | `io.readFile(path)`    | `string` or `null`   |
| `io.readLines`   | `io.readLines(path)`   | `list` or `null`     |
| `io.readBytes`   | `io.readBytes(path)`   | `list` or `null`     |

```fig
use io

# Read entire file as string
let content = io.readFile("data.txt")

# Read as list of lines (newlines stripped)
let lines = io.readLines("data.txt")
for (line in lines) { print(line) }

# Read as list of byte values (0-255)
let bytes = io.readBytes("image.png")
print(len(bytes))
```

All return `null` on failure.

### Writing files

| Function          | Signature                       | Returns | Mode       |
|-------------------|---------------------------------|---------|------------|
| `io.writeFile`    | `io.writeFile(path, content)`   | `bool`  | Overwrite  |
| `io.appendFile`   | `io.appendFile(path, content)`  | `bool`  | Append     |
| `io.writeLines`   | `io.writeLines(path, lines)`    | `bool`  | Overwrite  |
| `io.writeBytes`   | `io.writeBytes(path, bytes)`    | `bool`  | Overwrite  |

```fig
use io

io.writeFile("out.txt", "Hello, World!\n")

io.appendFile("log.txt", "New entry\n")

io.writeLines("list.txt", ["line 1", "line 2", "line 3"])

io.writeBytes("binary.dat", [0x48, 0x65, 0x6C, 0x6C, 0x6F])
```

All return `false` on failure.

### File information

| Function       | Signature             | Returns                    |
|----------------|-----------------------|----------------------------|
| `io.exists`    | `io.exists(path)`     | `bool`                     |
| `io.isFile`    | `io.isFile(path)`     | `bool`                     |
| `io.isDir`     | `io.isDir(path)`      | `bool`                     |
| `io.fileSize`  | `io.fileSize(path)`   | `int` (-1 on error)        |
| `io.stat`      | `io.stat(path)`       | `object` or `null`         |

`io.stat` returns an object with:

```fig
use io

let s = io.stat("data.txt")
# {
#   size: 1024,
#   isFile: true,
#   isDir: false,
#   modified: 1710000000,
#   accessed: 1710000000,
#   created: 1710000000,
#   permissions: 644
# }
```

### File manipulation

| Function     | Signature                | Returns |
|--------------|--------------------------|---------|
| `io.rename`  | `io.rename(old, new)`    | `bool`  |
| `io.copy`    | `io.copy(src, dst)`      | `bool`  |
| `io.remove`  | `io.remove(path)`        | `bool`  |

```fig
use io

io.copy("original.txt", "backup.txt")
io.rename("old_name.txt", "new_name.txt")
io.remove("temp.txt")
```

### Directories

| Function      | Signature            | Returns                |
|---------------|----------------------|------------------------|
| `io.mkdir`    | `io.mkdir(path)`     | `bool` (mode 0755)    |
| `io.rmdir`    | `io.rmdir(path)`     | `bool` (empty dirs only) |
| `io.listDir`  | `io.listDir(path)`   | `list` or `null`       |
| `io.glob`     | `io.glob(pattern)`   | `list`                 |

```fig
use io

io.mkdir("output")

let files = io.listDir(".")
print(files)

let logs = io.glob("logs/*.txt")
print(logs)

io.rmdir("empty_dir")
```

`io.listDir` excludes `.` and `..`.

### Temporary files

| Function       | Signature               | Returns  |
|----------------|-------------------------|----------|
| `io.tempDir`   | `io.tempDir()`          | `string` |
| `io.tempFile`  | `io.tempFile(prefix?)`  | `string` |

```fig
use io

let tmp = io.tempDir()        # "/tmp" or $TMPDIR
let f = io.tempFile("app_")   # creates a temp file, returns its path
```

---

## JSON

The `json` module provides serialization and parsing (`use json`).

### json.parse

Parses a JSON string into a FigC value:

```fig
use json

let data = json.parse('{"name": "Alice", "age": 30}')
print(data.name)   # Alice
print(data.age)    # 30

let list = json.parse("[1, 2, 3]")
print(list)   # [1, 2, 3]
```

Type mapping:

| JSON      | FigC    |
|-----------|---------|
| `null`    | `null`  |
| `true`    | `true`  |
| `false`   | `false` |
| integer   | `int`   |
| decimal   | `float` |
| string    | `string`|
| array     | `list`  |
| object    | `object`|

Raises a runtime error on invalid JSON.

### json.stringify

Converts any FigC value to a JSON string:

```fig
use json

let obj = {name: "Alice", age: 30, active: true}
print(json.stringify(obj))
# {"name": "Alice", "age": 30, "active": true}
```

Pretty-print with an indent parameter (number of spaces):

```fig
print(json.stringify(obj, 2))
# {
#   "name": "Alice",
#   "age": 30,
#   "active": true
# }
```

Non-serializable types (functions, structs, enums) and special float values (`NaN`, `Infinity`) are converted to `null`.

### File roundtrip

```fig
use io
use json

let config = {host: "localhost", port: 8080}
io.writeFile("config.json", json.stringify(config, 2))

let loaded = json.parse(io.readFile("config.json"))
print(loaded.host)   # localhost
```

---

## CSV

The `csv` module handles CSV data following RFC 4180 (`use csv`).

### Options

Most functions accept an optional `opts` object:

| Option      | Default | Description       |
|-------------|---------|-------------------|
| `delimiter` | `","`   | Field separator   |
| `quote`     | `"\""`  | Quote character   |

### Parsing

```fig
use csv

let data = csv.parse("a,b,c\n1,2,3\n4,5,6")
# [["a","b","c"], ["1","2","3"], ["4","5","6"]]

let rows = csv.parseWithHeader("name,age\nAlice,30\nBob,25")
# [{name: "Alice", age: "30"}, {name: "Bob", age: "25"}]
```

### Generating

```fig
use csv

let out = csv.stringify([["x", "y"], ["1", "2"]])
# "x,y\n1,2\n"

let out2 = csv.stringifyWithHeader([{name: "Alice", age: 30}])
# "name,age\nAlice,30\n"
```

Fields containing delimiters, quotes, or newlines are automatically quoted. Non-string values are converted (`null` → empty string).

### File operations

```fig
use csv

let data = csv.readFile("data.csv")
csv.writeFile("output.csv", [["a", "b"], ["1", "2"]])
```

### Utilities

```fig
use csv

let h = csv.headers("name,age\nAlice,30")
print(h)   # ["name", "age"]

let n = csv.count("a,b\n1,2\n3,4")
print(n)   # 3
```

### Custom delimiters

```fig
use csv

let data = csv.parse("a;b;c\n1;2;3", {delimiter: ";"})
print(data)   # [["a","b","c"], ["1","2","3"]]
```

---

## Path Utilities

The `path` module provides path manipulation (`use path`). Unlike `io` path functions, `path.join` normalizes paths by resolving `.` and `..`.

### Components

```fig
use path

print(path.basename("/home/user/file.txt"))   # file.txt
print(path.dirname("/home/user/file.txt"))    # /home/user
print(path.extname("archive.tar.gz"))         # .gz
print(path.stem("file.txt"))                  # file
```

`path.parse` breaks a path into its components:

```fig
let p = path.parse("/home/user/file.txt")
# {root: "/", dir: "/home/user", base: "file.txt", ext: ".txt", name: "file"}
```

`path.format` reconstructs from components:

```fig
print(path.format({dir: "/home/user", base: "file.txt"}))
# /home/user/file.txt
```

### Construction

```fig
use path

print(path.join("a", "b", "c"))          # a/b/c
print(path.join("a", "..", "b"))          # b
print(path.normalize("a//b/../c"))        # a/c
print(path.resolve("relative", "path"))   # /abs/current/relative/path
print(path.relative("/a/b/c", "/a/d"))    # ../../d
```

### Query

```fig
use path

print(path.isAbsolute("/usr/bin"))   # true
print(path.isRelative("./src"))      # true
print(path.hasExt("file.txt", ".txt"))   # true
print(path.hasExt("file.txt", "txt"))    # true (dot optional)
```

### Transformation

```fig
use path

print(path.changeExt("file.txt", ".md"))   # file.md
print(path.removeExt("file.txt"))          # file
print(path.expand("~/docs"))               # /home/user/docs
print(path.addSep("dir"))                  # dir/
print(path.removeSep("dir/"))              # dir
```

### System

```fig
use path

print(path.cwd())         # current working directory
print(path.home())         # home directory
print(path.sep)            # /
print(path.delimiter)      # :
print(path.tempDir())      # /tmp
```

### Utilities

```fig
use path

print(path.commonPrefix("/a/b/c", "/a/b/d"))   # /a/b
print(path.glob("file.txt", "*.txt"))           # true
print(path.segments("/a/b/c"))                  # ["a", "b", "c"]
```
