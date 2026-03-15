# `use path` — Manipulação de Caminhos

```fig
use path
```

Funções para manipulação de caminhos de arquivo como strings puras (sem acesso ao filesystem, exceto `cwd`, `home`, `resolve` e `expand`).

---

## Componentes

### path.basename(path) → string

Retorna o último componente do caminho.

```fig
print(path.basename("/home/user/docs/file.txt"))   # file.txt
print(path.basename("/home/user/docs/"))            # docs
```

### path.dirname(path) → string

Retorna a parte do diretório (sem o último componente).

```fig
print(path.dirname("/home/user/docs/file.txt"))   # /home/user/docs
print(path.dirname("/home/user"))                  # /home
```

### path.extname(path) → string

Retorna a extensão com o ponto. Retorna `""` se não houver extensão.

```fig
print(path.extname("file.tar.gz"))    # .gz
print(path.extname("Makefile"))       # (vazio)
```

### path.stem(path) → string

Retorna o nome do arquivo sem a extensão.

```fig
print(path.stem("/home/user/file.txt"))   # file
print(path.stem("archive.tar.gz"))        # archive.tar
```

### path.parse(path) → object

Decompõe o caminho em um objeto com `root`, `dir`, `base`, `ext` e `name`.

```fig
let p = path.parse("/home/user/file.txt")
print(p.root)   # /
print(p.dir)    # /home/user
print(p.base)   # file.txt
print(p.ext)    # .txt
print(p.name)   # file
```

### path.format(obj) → string

Reconstrói um caminho a partir de um objeto (inverso de `parse`).

```fig
print(path.format({dir: "/home/user", base: "report.pdf"}))
# /home/user/report.pdf

print(path.format({dir: "/tmp", name: "data", ext: ".csv"}))
# /tmp/data.csv
```

### path.segments(path) → list

Divide o caminho em uma lista de segmentos.

```fig
print(path.segments("/home/user/docs"))
# ["home", "user", "docs"]
```

---

## Construção

### path.join(...parts) → string

Junta segmentos com `/` e normaliza o resultado.

```fig
print(path.join("home", "user", "docs"))         # home/user/docs
print(path.join("/home", "user", "..", "admin"))  # /home/admin
```

### path.normalize(path) → string

Resolve `.` e `..`, remove barras duplas.

```fig
print(path.normalize("/home/user/../admin/./docs//file.txt"))
# /home/admin/docs/file.txt
```

### path.resolve(...parts) → string

Resolve para caminho absoluto a partir do diretório de trabalho atual.

```fig
let abs = path.resolve("subdir", "file.txt")
print(path.isAbsolute(abs))   # true
```

### path.relative(from, to) → string

Calcula o caminho relativo de `from` para `to`.

```fig
print(path.relative("/home/user/docs", "/home/user/photos/vacation"))
# ../photos/vacation
```

---

## Consulta

### path.isAbsolute(path) → bool

Retorna `true` se o caminho começa com `/`.

```fig
print(path.isAbsolute("/home/user"))     # true
print(path.isAbsolute("relative/path"))  # false
```

### path.isRelative(path) → bool

Retorna `true` se o caminho não começa com `/`.

```fig
print(path.isRelative("src/main.c"))   # true
print(path.isRelative("/usr/bin"))     # false
```

### path.hasExt(path, ext?) → bool

Verifica se o caminho possui extensão. Opcionalmente, verifica uma extensão específica.

```fig
print(path.hasExt("file.txt"))           # true
print(path.hasExt("file.txt", ".txt"))   # true
print(path.hasExt("file.txt", "md"))     # false
print(path.hasExt("Makefile"))           # false
```

---

## Transformação

### path.changeExt(path, newExt) → string

Troca a extensão do arquivo.

```fig
print(path.changeExt("/docs/report.txt", ".md"))   # /docs/report.md
print(path.changeExt("file", ".js"))                # file.js
```

### path.removeExt(path) → string

Remove a extensão do arquivo.

```fig
print(path.removeExt("/docs/report.txt"))   # /docs/report
print(path.removeExt("Makefile"))           # Makefile
```

### path.expand(path) → string

Expande `~` para o diretório home do usuário.

```fig
print(path.expand("~/projects"))   # /home/user/projects
print(path.expand("/absolute"))    # /absolute
```

### path.addSep(path) → string

Garante que o caminho termina com `/`.

```fig
print(path.addSep("/home/user"))    # /home/user/
print(path.addSep("/home/user/"))   # /home/user/
```

### path.removeSep(path) → string

Remove `/` do final do caminho.

```fig
print(path.removeSep("/home/user/"))   # /home/user
print(path.removeSep("/"))             # /
```

---

## Sistema

### path.cwd() → string

Retorna o diretório de trabalho atual.

```fig
print(path.cwd())   # /home/user/projects
```

### path.home() → string

Retorna o diretório home do usuário.

```fig
print(path.home())   # /home/user
```

### path.sep → string

Separador de caminho do sistema (`"/"`).

```fig
print(path.sep)   # /
```

### path.delimiter → string

Separador de variável PATH do sistema (`":"`).

```fig
print(path.delimiter)   # :
```

---

## Utilitários

### path.commonPrefix(...paths) → string

Retorna o prefixo de diretório comum entre vários caminhos.

```fig
print(path.commonPrefix("/home/user/docs", "/home/user/photos"))
# /home/user
```

### path.glob(path, pattern) → bool

Verifica se o caminho corresponde a um padrão glob (via `fnmatch`).

```fig
print(path.glob("file.txt", "*.txt"))      # true
print(path.glob("file.txt", "*.md"))       # false
print(path.glob("src/main.c", "src/*.c"))  # true
```

### path.tempDir() → string

Retorna o diretório temporário do sistema.

```fig
print(path.tempDir())   # /tmp
```
