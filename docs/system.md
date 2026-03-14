# Module: system

System utilities — command execution, user info, hardware info, and process control.

```fig
use system
```

---

## Command Execution

### `system.exec(cmd) → string`

Executes a shell command and returns its stdout (trailing newlines stripped).

```fig
let out = system.exec("whoami")
print(out)    # carlos
```

---

### `system.execAll(cmd) → {stdout, stderr, exitCode}`

Executes a shell command and returns an object with `stdout`, `stderr`, and `exitCode`.

```fig
let r = system.execAll("ls /nonexistent")
print(r.exitCode)  # 2
print(r.stderr)    # ls: cannot access '/nonexistent': ...
```

---

### `system.which(cmd) → string | null`

Returns the full path to an executable, or `null` if not found.

```fig
print(system.which("git"))    # /usr/bin/git
print(system.which("nope"))   # null
```

---

## Script Arguments

### `system.args → list`

List of CLI arguments passed to the script. Includes the interpreter command itself.

```fig
# fig run script.fig hello world
print(system.args)  # [fig, run, script.fig, hello, world]
```

---

## User Information

### `system.user() → string`

Returns the current username.

```fig
print(system.user())  # carlos
```

---

### `system.uid() → int`

Returns the current user's numeric ID.

```fig
print(system.uid())  # 1000
```

---

### `system.gid() → int`

Returns the current user's group ID.

```fig
print(system.gid())  # 1000
```

---

### `system.shell() → string | null`

Returns the user's default shell, or `null` if unavailable.

```fig
print(system.shell())  # /bin/zsh
```

---

### `system.isRoot() → bool`

Returns `true` if running as root (uid 0).

```fig
print(system.isRoot())  # false
```

---

## System Information

### `system.cpuCount() → int`

Returns the number of available CPU cores.

```fig
print(system.cpuCount())  # 8
```

---

### `system.totalMem() → int`

Returns total system memory in bytes.

```fig
print(system.totalMem())  # 17179869184
```

---

### `system.freeMem() → int`

Returns free system memory in bytes.

```fig
print(system.freeMem())  # 8589934592
```

---

### `system.uptime() → int`

Returns system uptime in seconds.

```fig
print(system.uptime())  # 86400
```

---

### `system.loadAvg() → list`

Returns the 1, 5, and 15-minute load averages as a list of floats.

```fig
let load = system.loadAvg()
print(load)  # [0.52, 0.48, 0.45]
```

---

### `system.locale() → string`

Returns the system locale.

```fig
print(system.locale())  # pt_BR.UTF-8
```

---

## Process Control

### `system.kill(pid, signal) → bool`

Sends a signal to a process. Returns `true` on success.

```fig
system.kill(12345, 15)  # SIGTERM
```

---

### `system.open(target) → bool`

Opens a file or URL with the system's default application (`xdg-open`).

```fig
system.open("https://figc.dev")
system.open("/home/user/report.pdf")
```
