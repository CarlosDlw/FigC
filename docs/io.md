# use io — Biblioteca de I/O

Módulo builtin para operações de entrada/saída com arquivos e sistema de arquivos em FigC.

```fig
use io
```

> Baseado em POSIX/C padrão. Sem dependências externas.

---

## Leitura de Arquivos

### io.readFile(path) → string
Lê o conteúdo inteiro de um arquivo como string.
```fig
let content = io.readFile("data.txt")
print(content)
```
Retorna `null` se o arquivo não existir ou não puder ser lido.

### io.readLines(path) → list
Lê o arquivo e retorna uma lista de strings, uma por linha. Remove o `\n` de cada linha.
```fig
let lines = io.readLines("config.txt")
for line in lines {
    print(line)
}
```
Retorna `null` se o arquivo não existir.

### io.readBytes(path) → list
Lê o arquivo em modo binário e retorna uma lista de inteiros (0–255), um por byte.
```fig
let bytes = io.readBytes("image.bin")
print(arrays.len(bytes))    # tamanho em bytes
```
Retorna `null` se o arquivo não existir.

---

## Escrita de Arquivos

### io.writeFile(path, content) → bool
Escreve uma string no arquivo, criando ou sobrescrevendo. Retorna `true` em sucesso.
```fig
io.writeFile("output.txt", "Hello, FigC!")
```

### io.appendFile(path, content) → bool
Adiciona conteúdo ao final de um arquivo existente (ou cria se não existir).
```fig
io.appendFile("log.txt", "nova entrada\n")
```

### io.writeLines(path, lines) → bool
Escreve uma lista de strings como linhas (adiciona `\n` após cada).
```fig
io.writeLines("nomes.txt", ["Alice", "Bob", "Carlos"])
```

### io.writeBytes(path, bytes) → bool
Escreve uma lista de inteiros (0–255) como bytes em modo binário.
```fig
io.writeBytes("out.bin", [0x48, 0x65, 0x6C, 0x6C, 0x6F])
```

---

## Informações de Arquivos

### io.exists(path) → bool
Verifica se um arquivo ou diretório existe.
```fig
if io.exists("config.txt") {
    print("arquivo encontrado")
}
```

### io.isFile(path) → bool
Retorna `true` se o caminho é um arquivo regular.
```fig
io.isFile("data.txt")       # true
io.isFile("src/")           # false
```

### io.isDir(path) → bool
Retorna `true` se o caminho é um diretório.
```fig
io.isDir("src/")            # true
io.isDir("main.fig")        # false
```

### io.fileSize(path) → int
Retorna o tamanho do arquivo em bytes. Retorna `-1` se não existir.
```fig
let size = io.fileSize("data.txt")
print("tamanho:", size, "bytes")
```

### io.stat(path) → object
Retorna informações detalhadas do arquivo/diretório.
```fig
let info = io.stat("data.txt")
# {
#     size: 1024,
#     isFile: true,
#     isDir: false,
#     modified: 1710300000,
#     accessed: 1710300000,
#     created: 1710200000,
#     permissions: 420
# }
```
Retorna `null` se o caminho não existir.

---

## Manipulação de Arquivos e Diretórios

### io.rename(oldPath, newPath) → bool
Renomeia ou move um arquivo/diretório.
```fig
io.rename("old.txt", "new.txt")
io.rename("file.txt", "subdir/file.txt")
```

### io.copy(src, dst) → bool
Copia um arquivo. Retorna `true` em sucesso.
```fig
io.copy("original.txt", "backup.txt")
```

### io.remove(path) → bool
Remove um arquivo. Retorna `true` em sucesso.
```fig
io.remove("temp.txt")
```

### io.mkdir(path) → bool
Cria um diretório. Retorna `true` em sucesso.
```fig
io.mkdir("output")
```

### io.rmdir(path) → bool
Remove um diretório **vazio**. Retorna `true` em sucesso.
```fig
io.rmdir("output")
```

---

## Listagem de Diretórios

### io.listDir(path) → list
Retorna uma lista com os nomes das entradas de um diretório (arquivos e subdiretórios). Não inclui `.` nem `..`.
```fig
let entries = io.listDir("src/")
for name in entries {
    print(name)
}
```
Retorna `null` se o diretório não existir.

### io.glob(pattern) → list
Retorna uma lista de caminhos que correspondem ao padrão glob.
```fig
let figs = io.glob("examples/*.fig")
let all_c = io.glob("src/*.c")
```
Retorna lista vazia se nenhum arquivo corresponder.

---

## Caminhos

### io.absPath(path) → string
Retorna o caminho absoluto.
```fig
io.absPath("data.txt")      # "/home/user/project/data.txt"
```

### io.baseName(path) → string
Retorna o nome do arquivo sem o diretório.
```fig
io.baseName("/home/user/file.txt")  # "file.txt"
io.baseName("src/main.c")          # "main.c"
```

### io.dirName(path) → string
Retorna a parte do diretório do caminho.
```fig
io.dirName("/home/user/file.txt")  # "/home/user"
io.dirName("src/main.c")          # "src"
```

### io.extension(path) → string
Retorna a extensão do arquivo (com o ponto).
```fig
io.extension("main.fig")    # ".fig"
io.extension("Makefile")    # ""
io.extension("a.b.c")       # ".c"
```

### io.join(...parts) → string
Junta partes de um caminho com o separador correto.
```fig
io.join("src", "modules", "io.c")   # "src/modules/io.c"
io.join("/home", "user", "file")    # "/home/user/file"
```

---

## Entrada do Usuário

### io.input(prompt?) → string
Lê uma linha da entrada padrão (stdin). Exibe o prompt opcional antes de ler.
```fig
let name = io.input("Seu nome: ")
print("Olá,", name)

let line = io.input()        # sem prompt
```

---

## Temporários

### io.tempDir() → string
Retorna o caminho do diretório temporário do sistema.
```fig
let tmp = io.tempDir()       # "/tmp"
```

### io.tempFile(prefix?) → string
Cria um arquivo temporário e retorna seu caminho. O prefixo é opcional.
```fig
let path = io.tempFile("fig_")
io.writeFile(path, "dados temporários")
# ... usar e depois limpar
io.remove(path)
```

---

## Resumo

| Função | Descrição |
|--------|-----------|
| `readFile(path)` | Lê arquivo inteiro como string |
| `readLines(path)` | Lê arquivo como lista de linhas |
| `readBytes(path)` | Lê arquivo como lista de bytes |
| `writeFile(path, content)` | Escreve/sobrescreve arquivo |
| `appendFile(path, content)` | Adiciona ao final do arquivo |
| `writeLines(path, lines)` | Escreve lista de linhas |
| `writeBytes(path, bytes)` | Escreve lista de bytes |
| `exists(path)` | Verifica existência |
| `isFile(path)` | É arquivo regular? |
| `isDir(path)` | É diretório? |
| `fileSize(path)` | Tamanho em bytes |
| `stat(path)` | Informações detalhadas |
| `rename(old, new)` | Renomeia/move |
| `copy(src, dst)` | Copia arquivo |
| `remove(path)` | Remove arquivo |
| `mkdir(path)` | Cria diretório |
| `rmdir(path)` | Remove diretório vazio |
| `listDir(path)` | Lista entradas do diretório |
| `glob(pattern)` | Busca por padrão glob |
| `absPath(path)` | Caminho absoluto |
| `baseName(path)` | Nome do arquivo |
| `dirName(path)` | Diretório pai |
| `extension(path)` | Extensão do arquivo |
| `join(...parts)` | Junta partes do caminho |
| `input(prompt?)` | Lê linha do stdin |
| `tempDir()` | Diretório temporário |
| `tempFile(prefix?)` | Cria arquivo temporário |

**Total: 26 funções** em 7 categorias.
