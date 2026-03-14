# use runtime

Módulo de introspecção do interpretador e interação com o ambiente de execução.

```fig
use runtime
```

---

## Introspecção de Tipo

### runtime.type(value) → string

Retorna o nome do tipo de `value` como string.

```fig
print(runtime.type(42))        # "int"
print(runtime.type("hello"))   # "string"
print(runtime.type([1, 2]))    # "list"
print(runtime.type(null))      # "null"
print(runtime.type(true))      # "bool"
print(runtime.type(3.14))      # "float"
print(runtime.type({a: 1}))    # "object"
```

Tipos possíveis: `"null"`, `"bool"`, `"int"`, `"float"`, `"string"`, `"list"`, `"object"`, `"function"`, `"struct_def"`, `"instance"`, `"enum"`, `"native_fn"`, `"future"`.

---

## Informações do Interpretador

### runtime.version() → string

Retorna a versão do FigC.

```fig
print(runtime.version())  # "FigC 0.1"
```

### runtime.platform() → string

Retorna o nome do sistema operacional.

```fig
print(runtime.platform())  # "linux", "macos", "windows", "freebsd" ou "unknown"
```

### runtime.arch() → string

Retorna a arquitetura do processador.

```fig
print(runtime.arch())  # "x86_64", "x86", "aarch64", "arm", "riscv" ou "unknown"
```

---

## Processo e Ambiente

### runtime.exit(code?)

Encerra o programa com o código de saída fornecido (padrão: 0).

```fig
runtime.exit(0)   # saída normal
runtime.exit(1)   # saída com erro
```

### runtime.env(key) → string | null

Retorna o valor da variável de ambiente `key`, ou `null` se não existir.

```fig
let path = runtime.env("PATH")
print(path)

let missing = runtime.env("INEXISTENTE")
print(missing)  # null
```

### runtime.setEnv(key, value)

Define uma variável de ambiente para o processo atual.

```fig
runtime.setEnv("MY_VAR", "hello")
print(runtime.env("MY_VAR"))  # "hello"
```

### runtime.pid() → int

Retorna o PID (process ID) do processo atual.

```fig
print(runtime.pid())  # ex: 12345
```

### runtime.cwd() → string

Retorna o diretório de trabalho atual.

```fig
print(runtime.cwd())  # ex: "/home/user/project"
```

### runtime.hostname() → string

Retorna o nome do host da máquina.

```fig
print(runtime.hostname())  # ex: "mymachine"
```

---

## Temporização

### runtime.clock() → float

Retorna o tempo monotônico em milissegundos (alta resolução). Útil para medir duração de operações.

```fig
let t1 = runtime.clock()
# ... operação ...
let t2 = runtime.clock()
print("duração:", t2 - t1, "ms")
```

### runtime.sleep(ms)

Pausa a execução por `ms` milissegundos.

```fig
runtime.sleep(100)  # pausa por 100ms
```

---

## Resumo

| Função | Retorno | Descrição |
|--------|---------|-----------|
| `type(val)` | `string` | Nome do tipo do valor |
| `version()` | `string` | Versão do FigC |
| `platform()` | `string` | Sistema operacional |
| `arch()` | `string` | Arquitetura do processador |
| `exit(code?)` | — | Encerra o programa |
| `env(key)` | `string\|null` | Variável de ambiente |
| `setEnv(key, val)` | `null` | Define variável de ambiente |
| `pid()` | `int` | PID do processo |
| `cwd()` | `string` | Diretório de trabalho |
| `hostname()` | `string` | Nome do host |
| `clock()` | `float` | Tempo monotônico (ms) |
| `sleep(ms)` | `null` | Pausa a execução |
