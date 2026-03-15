# FigC — System Requirements

Requirements for building and running FigC from source.

---

## Supported Platforms

FigC targets **Linux**. It uses POSIX APIs (`unistd.h`, `sys/socket.h`, `dlfcn.h`, `dirent.h`, `libgen.h`) and is not currently portable to Windows or macOS without modifications.

---

## Build Requirements

| Requirement          | Details                                         |
|----------------------|-------------------------------------------------|
| **C Compiler**       | GCC with `-std=gnu99` support (GCC 4.8+)        |
| **Make**             | GNU Make                                         |
| **libm**             | Standard math library (typically included with libc) |
| **libffi**           | Foreign function interface library (`libffi-dev`) |
| **libdl**            | Dynamic loading library (typically included with libc) |
| **libsqlite3**       | SQLite3 library (`libsqlite3-dev`)               |

### Installing dependencies

#### Debian / Ubuntu

```sh
sudo apt install build-essential libffi-dev libsqlite3-dev
```

#### Fedora / RHEL

```sh
sudo dnf install gcc make libffi-devel sqlite-devel
```

#### Arch Linux

```sh
sudo pacman -S gcc make libffi sqlite
```

---

## Building

```sh
cd src && make
```

This produces the `fig` binary at `src/fig`. The compiler flags used are:

```
gcc -std=gnu99 -O2 -Wall -Wextra
```

Linked libraries: `-lm -lffi -ldl -lsqlite3`

---

## Optional: VS Code Extension

The FigC language extension (syntax highlighting, LSP integration) requires:

| Requirement | Details            |
|-------------|--------------------|
| **Node.js** | For compiling the extension |
| **npm**     | Package manager    |
| **VS Code** | Editor             |

Install the extension (Linux only):

```sh
./deploy-extension-vscode-linux_only.sh
```

---

## Runtime Requirements

No additional runtime dependencies beyond the linked libraries. The `fig` binary is self-contained.

Third-party package management (`fig install`) requires:

| Requirement | Details                                  |
|-------------|------------------------------------------|
| **git**     | For cloning packages from GitHub         |
| **Network** | Internet access for `fig install/update` |

Packages are stored in `~/.fig/libs/` and the registry in `~/.fig/registry.json`.
