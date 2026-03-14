# use debug — Biblioteca de Depuração

Módulo builtin com utilitários de depuração para FigC.

```fig
use debug
```

---

## Inspeção

### debug.inspect(value) → string
Retorna uma representação detalhada do valor, incluindo tipo e conteúdo.
```fig
debug.inspect(42)            # "int: 42"
debug.inspect("hello")       # "string(5): \"hello\""
debug.inspect([1, 2, 3])     # "list(3): [1, 2, 3]"
debug.inspect(null)          # "null"
debug.inspect(true)          # "bool: true"
```

### debug.dump(...values) → null
Imprime a inspeção detalhada de um ou mais valores em **stderr**. Útil para debug sem poluir stdout.
```fig
debug.dump(x)                # [DUMP] int: 42
debug.dump(a, b, c)          # [DUMP] string(3): "abc" | int: 10 | bool: false
```

### debug.keys(object) → list
Retorna a lista de chaves de um objeto ou struct.
```fig
let obj = {name: "fig", version: 1}
debug.keys(obj)              # ["name", "version"]
```

### debug.values(object) → list
Retorna a lista de valores de um objeto ou struct.
```fig
let obj = {name: "fig", version: 1}
debug.values(obj)            # ["fig", 1]
```

### debug.size(value) → int
Retorna o "tamanho" de um valor: comprimento de string, quantidade de itens em lista, número de chaves em objeto. Para outros tipos retorna -1.
```fig
debug.size("hello")          # 5
debug.size([1, 2, 3])        # 3
debug.size({a: 1, b: 2})     # 2
debug.size(42)               # -1
```

---

## Temporização

### debug.timerStart(label?) → string
Inicia um timer com o label dado (ou "default" se omitido). Retorna o label usado.
```fig
debug.timerStart("load")     # "load"
debug.timerStart()           # "default"
```

### debug.timerStop(label?) → float
Para o timer e retorna o tempo decorrido em milissegundos. Remove o timer.
```fig
debug.timerStart("load")
# ... código ...
debug.timerStop("load")      # 42.738
```

### debug.elapsed(label?) → float
Retorna o tempo decorrido em milissegundos **sem** parar o timer.
```fig
debug.timerStart("loop")
# ... iteração 1 ...
debug.elapsed("loop")        # 10.5
# ... iteração 2 ...
debug.elapsed("loop")        # 21.3
debug.timerStop("loop")      # 30.1
```

### debug.sleep(ms) → null
Pausa a execução por `ms` milissegundos.
```fig
debug.sleep(1000)            # pausa 1 segundo
```

---

## Logging

Funções de logging escrevem em **stderr** com prefixo de nível e timestamp.
O nível mínimo padrão é `"TRACE"` (mostra tudo).

Níveis (do menor para o maior): `TRACE` < `INFO` < `WARN` < `ERROR`.

### debug.log(level, ...args) → null
Escreve uma mensagem de log com o nível especificado.
```fig
debug.log("INFO", "servidor iniciado na porta", 8080)
# [INFO 14:30:05] servidor iniciado na porta 8080
```

### debug.info(...args) → null
Atalho para `debug.log("INFO", ...)`.
```fig
debug.info("conexão aberta")
# [INFO 14:30:05] conexão aberta
```

### debug.warn(...args) → null
Atalho para `debug.log("WARN", ...)`.
```fig
debug.warn("memória alta:", used, "bytes")
# [WARN 14:30:05] memória alta: 1048576 bytes
```

### debug.error(...args) → null
Atalho para `debug.log("ERROR", ...)`.
```fig
debug.error("falha ao abrir arquivo:", path)
# [ERROR 14:30:05] falha ao abrir arquivo: /tmp/data.txt
```

### debug.trace(...args) → null
Atalho para `debug.log("TRACE", ...)`.
```fig
debug.trace("entrando na função parse")
# [TRACE 14:30:05] entrando na função parse
```

### debug.setLevel(level) → null
Define o nível mínimo de log. Mensagens abaixo desse nível são silenciadas.
```fig
debug.setLevel("WARN")
debug.info("ignorada")       # (nada)
debug.warn("aparece!")       # [WARN 14:30:05] aparece!
debug.setLevel("TRACE")     # volta a mostrar tudo
```

---

## Snapshots

Sistema de captura de valores em pontos do código para comparação posterior.

### debug.snapshot(label, value) → null
Salva um snapshot rotulado do valor.
```fig
debug.snapshot("antes", x)
# ... modifica x ...
debug.snapshot("depois", x)
```

### debug.snapshots() → list
Retorna a lista de todos os snapshots salvos como objetos `{label, value, timestamp}`.
```fig
let snaps = debug.snapshots()
print(snaps)
# [{label: "antes", value: 10, timestamp: 1773619200}, {label: "depois", value: 42, timestamp: 1773619201}]
```

### debug.clearSnapshots() → null
Remove todos os snapshots salvos.
```fig
debug.clearSnapshots()
debug.snapshots()            # []
```

---

## Contadores

Contadores nomeados para rastrear ocorrências durante a execução.

### debug.count(label?) → int
Incrementa o contador com o label dado (ou "default") e retorna o novo valor.
```fig
for i in range(5) {
    debug.count("loop")
}
debug.countGet("loop")       # 5
```

### debug.countGet(label?) → int
Retorna o valor atual do contador sem incrementar.
```fig
debug.count("calls")        # 1
debug.count("calls")        # 2
debug.countGet("calls")     # 2
```

### debug.countReset(label?) → null
Reseta o contador para zero.
```fig
debug.count("x")             # 1
debug.count("x")             # 2
debug.countReset("x")
debug.countGet("x")          # 0
```

---

## Resumo

| Função              | Retorno  | Descrição                              |
|---------------------|----------|----------------------------------------|
| `inspect`           | string   | Representação detalhada com tipo       |
| `dump`              | null     | Imprime inspeção em stderr             |
| `keys`              | list     | Chaves de objeto/struct                |
| `values`            | list     | Valores de objeto/struct               |
| `size`              | int      | Tamanho do valor                       |
| `timerStart`        | string   | Inicia timer                           |
| `timerStop`         | float    | Para timer, retorna ms                 |
| `elapsed`           | float    | Tempo decorrido sem parar              |
| `sleep`             | null     | Pausa execução em ms                   |
| `log`               | null     | Log com nível customizado              |
| `info`              | null     | Log nível INFO                         |
| `warn`              | null     | Log nível WARN                         |
| `error`             | null     | Log nível ERROR                        |
| `trace`             | null     | Log nível TRACE                        |
| `setLevel`          | null     | Define nível mínimo de log             |
| `snapshot`          | null     | Salva snapshot rotulado                |
| `snapshots`         | list     | Retorna todos os snapshots             |
| `clearSnapshots`    | null     | Limpa snapshots                        |
| `count`             | int      | Incrementa e retorna contador          |
| `countGet`          | int      | Retorna contador sem incrementar       |
| `countReset`        | null     | Reseta contador                        |

**Total: 21 funções** em 5 categorias.
