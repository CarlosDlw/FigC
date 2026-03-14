# `use objects` — Manipulação de objetos (dicionários key-value)

```fig
use objects
```

Fornece funções para inspecionar, transformar e manipular objetos FigC (mapas `{ chave: valor }`).

---

## Acesso e Inspeção

### objects.keys(obj) → list

Retorna lista com todas as chaves do objeto.

```fig
let o = { name: "fig", version: 1 }
print(objects.keys(o))       # ["name", "version"]
```

### objects.values(obj) → list

Retorna lista com todos os valores do objeto.

```fig
let o = { a: 1, b: 2, c: 3 }
print(objects.values(o))     # [1, 2, 3]
```

### objects.entries(obj) → list

Retorna lista de pares `[chave, valor]`.

```fig
let o = { x: 10, y: 20 }
print(objects.entries(o))    # [["x", 10], ["y", 20]]
```

### objects.len(obj) → int

Retorna o número de chaves do objeto.

```fig
print(objects.len({ a: 1, b: 2 }))   # 2
print(objects.len({}))                # 0
```

### objects.has(obj, key) → bool

Verifica se o objeto possui a chave indicada.

```fig
let o = { name: "fig" }
print(objects.has(o, "name"))   # true
print(objects.has(o, "age"))    # false
```

### objects.get(obj, key, default?) → value

Retorna o valor da chave, ou `default` (ou `null`) se não existir.

```fig
let o = { a: 1 }
print(objects.get(o, "a"))          # 1
print(objects.get(o, "b"))          # null
print(objects.get(o, "b", 42))      # 42
```

### objects.isEmpty(obj) → bool

Retorna `true` se o objeto não possui chaves.

```fig
print(objects.isEmpty({}))           # true
print(objects.isEmpty({ a: 1 }))     # false
```

---

## Adição e Remoção

### objects.set(obj, key, value) → object

Retorna novo objeto com a chave definida/atualizada.

```fig
let o = { a: 1 }
let o2 = objects.set(o, "b", 2)
print(o2)    # {a: 1, b: 2}
```

### objects.remove(obj, key) → object

Retorna novo objeto sem a chave indicada.

```fig
let o = { a: 1, b: 2, c: 3 }
let o2 = objects.remove(o, "b")
print(o2)    # {a: 1, c: 3}
```

### objects.clear(obj) → object

Retorna um objeto vazio.

```fig
let o = { a: 1, b: 2 }
print(objects.clear(o))   # {}
```

---

## Transformação

### objects.merge(a, b) → object

Retorna novo objeto com todas as chaves de `a` e `b`. Chaves de `b` sobrescrevem as de `a`.

```fig
let a = { x: 1, y: 2 }
let b = { y: 3, z: 4 }
print(objects.merge(a, b))   # {x: 1, y: 3, z: 4}
```

### objects.pick(obj, keysList) → object

Retorna novo objeto contendo apenas as chaves listadas.

```fig
let o = { a: 1, b: 2, c: 3 }
print(objects.pick(o, ["a", "c"]))   # {a: 1, c: 3}
```

### objects.omit(obj, keysList) → object

Retorna novo objeto excluindo as chaves listadas.

```fig
let o = { a: 1, b: 2, c: 3 }
print(objects.omit(o, ["b"]))   # {a: 1, c: 3}
```

### objects.map(obj, fn) → object

Aplica `fn(key, value)` a cada par e retorna novo objeto com os valores transformados.

```fig
let o = { a: 1, b: 2 }
let o2 = objects.map(o, fn(k, v) { return v * 10 })
print(o2)    # {a: 10, b: 20}
```

### objects.filter(obj, fn) → object

Retorna novo objeto contendo apenas os pares para os quais `fn(key, value)` retorna truthy.

```fig
let o = { a: 1, b: 2, c: 3 }
let o2 = objects.filter(o, fn(k, v) { return v > 1 })
print(o2)    # {b: 2, c: 3}
```

### objects.forEach(obj, fn) → null

Executa `fn(key, value)` para cada par. Não retorna nada.

```fig
let o = { x: 10, y: 20 }
objects.forEach(o, fn(k, v) {
    print(k, "=", v)
})
# x = 10
# y = 20
```

### objects.reduce(obj, fn, initial) → value

Reduz o objeto a um único valor via `fn(acc, key, value)`.

```fig
let o = { a: 1, b: 2, c: 3 }
let total = objects.reduce(o, fn(acc, k, v) { return acc + v }, 0)
print(total)  # 6
```

### objects.mapKeys(obj, fn) → object

Aplica `fn(key)` para transformar as chaves, mantendo os valores.

```fig
let o = { name: "fig", version: "1" }
let o2 = objects.mapKeys(o, fn(k) { return "prefix_" + k })
print(o2)    # {prefix_name: "fig", prefix_version: "1"}
```

---

## Conversão

### objects.fromEntries(entries) → object

Cria um objeto a partir de uma lista de pares `[chave, valor]`.

```fig
let pairs = [["a", 1], ["b", 2]]
print(objects.fromEntries(pairs))   # {a: 1, b: 2}
```

### objects.toList(obj) → list

Alias de `entries`. Retorna lista de pares `[chave, valor]`.

```fig
let o = { a: 1, b: 2 }
print(objects.toList(o))   # [["a", 1], ["b", 2]]
```

### objects.toString(obj) → string

Serializa o objeto para string.

```fig
let o = { x: 1, y: 2 }
print(objects.toString(o))   # {x: 1, y: 2}
```

---

## Comparação e Teste

### objects.equals(a, b) → bool

Compara dois objetos por valor (deep equality), diferente do `==` que compara por referência.

```fig
let a = { x: 1, y: 2 }
let b = { x: 1, y: 2 }
print(a == b)               # false  (referência)
print(objects.equals(a, b)) # true   (valor)
```

### objects.contains(obj, value) → bool

Verifica se algum valor do objeto é igual ao valor dado.

```fig
let o = { a: 1, b: 2, c: 3 }
print(objects.contains(o, 2))   # true
print(objects.contains(o, 9))   # false
```

### objects.isObject(value) → bool

Retorna `true` se o valor é do tipo object.

```fig
print(objects.isObject({ a: 1 }))  # true
print(objects.isObject([1, 2]))    # false
print(objects.isObject(42))        # false
```

---

## Cópia

### objects.copy(obj) → object

Retorna cópia rasa (shallow copy) do objeto.

```fig
let o = { a: 1, b: 2 }
let c = objects.copy(o)
print(c)           # {a: 1, b: 2}
```

### objects.deepCopy(obj) → object

Retorna cópia profunda (deep copy) do objeto.

```fig
let o = { a: { nested: true }, b: 2 }
let c = objects.deepCopy(o)
print(c)    # {a: {nested: true}, b: 2}
```

---

## Iteração Avançada

### objects.find(obj, fn) → list | null

Retorna o primeiro par `[key, value]` para o qual `fn(key, value)` é truthy, ou `null`.

```fig
let o = { a: 1, b: 5, c: 3 }
print(objects.find(o, fn(k, v) { return v > 4 }))   # ["b", 5]
print(objects.find(o, fn(k, v) { return v > 10 }))  # null
```

### objects.every(obj, fn) → bool

Retorna `true` se `fn(key, value)` é truthy para **todos** os pares.

```fig
let o = { a: 2, b: 4, c: 6 }
print(objects.every(o, fn(k, v) { return v > 0 }))    # true
print(objects.every(o, fn(k, v) { return v > 3 }))    # false
```

### objects.some(obj, fn) → bool

Retorna `true` se `fn(key, value)` é truthy para **pelo menos um** par.

```fig
let o = { a: 1, b: 2, c: 3 }
print(objects.some(o, fn(k, v) { return v == 2 }))    # true
print(objects.some(o, fn(k, v) { return v > 10 }))    # false
```

### objects.count(obj, fn) → int

Conta quantos pares satisfazem `fn(key, value)`.

```fig
let o = { a: 1, b: 2, c: 3, d: 4 }
print(objects.count(o, fn(k, v) { return v > 2 }))   # 2
```

---

## Utilitários

### objects.freeze(obj) → object

Retorna cópia do objeto (imutabilidade de referência — FigC não tem freeze nativo, então retorna deep copy).

```fig
let o = { a: 1 }
let frozen = objects.freeze(o)
print(frozen)   # {a: 1}
```

### objects.assign(target, ...sources) → object

Copia todas as chaves dos objetos `sources` para um novo objeto baseado em `target`. Chaves posteriores sobrescrevem.

```fig
let a = { x: 1 }
let b = { y: 2 }
let c = { x: 99, z: 3 }
print(objects.assign(a, b, c))   # {x: 99, y: 2, z: 3}
```

### objects.defaults(obj, defaults) → object

Retorna novo objeto com as chaves de `defaults` que não existem em `obj`.

```fig
let o = { name: "fig" }
let d = { name: "?", version: 1, debug: false }
print(objects.defaults(o, d))   # {name: "fig", version: 1, debug: false}
```

### objects.invert(obj) → object

Inverte chaves e valores (valores viram chaves e vice-versa). Valores devem ser strings ou inteiros.

```fig
let o = { a: "x", b: "y" }
print(objects.invert(o))   # {x: "a", y: "b"}
```

### objects.groupBy(list, fn) → object

Agrupa elementos de uma lista em um objeto, usando `fn(item)` como chave.

```fig
let items = [1, 2, 3, 4, 5, 6]
let grouped = objects.groupBy(items, fn(v) {
    if (v % 2 == 0) { return "even" }
    return "odd"
})
print(grouped)   # {odd: [1, 3, 5], even: [2, 4, 6]}
```

### objects.zip(keys, values) → object

Cria um objeto combinando uma lista de chaves com uma lista de valores.

```fig
let k = ["a", "b", "c"]
let v = [1, 2, 3]
print(objects.zip(k, v))   # {a: 1, b: 2, c: 3}
```

---

## Resumo

| Categoria               | Funções                                                                   |
|--------------------------|---------------------------------------------------------------------------|
| Acesso e Inspeção        | `keys`, `values`, `entries`, `len`, `has`, `get`, `isEmpty`               |
| Adição e Remoção         | `set`, `remove`, `clear`                                                  |
| Transformação            | `merge`, `pick`, `omit`, `map`, `filter`, `forEach`, `reduce`, `mapKeys`  |
| Conversão                | `fromEntries`, `toList`, `toString`                                       |
| Comparação e Teste       | `equals`, `contains`, `isObject`                                          |
| Cópia                    | `copy`, `deepCopy`                                                        |
| Iteração Avançada        | `find`, `every`, `some`, `count`                                          |
| Utilitários              | `freeze`, `assign`, `defaults`, `invert`, `groupBy`, `zip`               |

**Total: 37 funções**
