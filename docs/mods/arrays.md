# use arrays — Biblioteca de Arrays

Módulo builtin para manipulação de listas/arrays em FigC.

```fig
use arrays
```

---

## Acesso e Informação

### arrays.len(list) → int
Retorna o número de elementos.
```fig
arrays.len([1, 2, 3])       # 3
arrays.len([])               # 0
```

### arrays.get(list, index, default?) → value
Acesso seguro por índice. Retorna `default` (ou `null`) se fora dos limites.
```fig
let a = [10, 20, 30]
arrays.get(a, 1)             # 20
arrays.get(a, 99, -1)        # -1
```

### arrays.first(list) → value
Retorna o primeiro elemento, ou `null` se vazio.
```fig
arrays.first([5, 6, 7])     # 5
```

### arrays.last(list) → value
Retorna o último elemento, ou `null` se vazio.
```fig
arrays.last([5, 6, 7])      # 7
```

### arrays.isEmpty(list) → bool
```fig
arrays.isEmpty([])           # true
arrays.isEmpty([1])          # false
```

---

## Adição e Remoção

### arrays.push(list, value) → null
Adiciona ao final. Modifica a lista in-place.
```fig
let a = [1, 2]
arrays.push(a, 3)
print(a)                    # [1, 2, 3]
```

### arrays.pop(list) → value
Remove e retorna o último elemento. Retorna `null` se vazio.
```fig
let a = [1, 2, 3]
let x = arrays.pop(a)       # x = 3, a = [1, 2]
```

### arrays.unshift(list, value) → null
Adiciona ao início. Modifica a lista in-place.
```fig
let a = [2, 3]
arrays.unshift(a, 1)
print(a)                    # [1, 2, 3]
```

### arrays.shift(list) → value
Remove e retorna o primeiro elemento.
```fig
let a = [1, 2, 3]
let x = arrays.shift(a)     # x = 1, a = [2, 3]
```

### arrays.insert(list, index, value) → null
Insere em uma posição específica. Modifica a lista in-place.
```fig
let a = [1, 3]
arrays.insert(a, 1, 2)
print(a)                    # [1, 2, 3]
```

### arrays.remove(list, index) → value
Remove por índice e retorna o valor removido.
```fig
let a = [10, 20, 30]
arrays.remove(a, 1)         # 20, a = [10, 30]
```

### arrays.clear(list) → null
Remove todos os elementos. Modifica a lista in-place.
```fig
let a = [1, 2, 3]
arrays.clear(a)
print(a)                    # []
```

---

## Busca

### arrays.indexOf(list, value) → int
Retorna o índice da primeira ocorrência, ou `-1`.
```fig
arrays.indexOf([10, 20, 30], 20)     # 1
arrays.indexOf([10, 20, 30], 99)     # -1
```

### arrays.lastIndexOf(list, value) → int
Retorna o índice da última ocorrência, ou `-1`.
```fig
arrays.lastIndexOf([1, 2, 1, 3], 1)  # 2
```

### arrays.contains(list, value) → bool
```fig
arrays.contains([1, 2, 3], 2)       # true
```

### arrays.find(list, fn) → value
Retorna o primeiro elemento onde `fn(el)` é truthy, ou `null`.
```fig
let result = arrays.find([1, 5, 12, 3], fn(x) { x > 10 })
# result = 12
```

### arrays.findIndex(list, fn) → int
Retorna o índice do primeiro elemento onde `fn(el)` é truthy, ou `-1`.
```fig
arrays.findIndex([1, 5, 12], fn(x) { x > 4 })   # 1
```

### arrays.count(list, fn) → int
Conta elementos onde `fn(el)` é truthy.
```fig
arrays.count([1, 2, 3, 4, 5], fn(x) { x > 3 })  # 2
```

---

## Transformação

### arrays.map(list, fn) → list
Cria nova lista aplicando `fn(el, index?)` a cada elemento.
```fig
arrays.map([1, 2, 3], fn(x) { x * 2 })           # [2, 4, 6]
```

### arrays.filter(list, fn) → list
Cria nova lista com elementos onde `fn(el)` é truthy.
```fig
arrays.filter([1, 2, 3, 4, 5], fn(x) { x > 3 })  # [4, 5]
```

### arrays.reduce(list, fn, initial?) → value
Reduz a lista a um único valor. `fn(acc, el)`.
```fig
arrays.reduce([1, 2, 3, 4], fn(acc, x) { acc + x }, 0)   # 10
```

### arrays.forEach(list, fn) → null
Executa `fn(el, index?)` para cada elemento. Não retorna nada.
```fig
arrays.forEach(["a", "b", "c"], fn(el, i) {
    print(i + ": " + el)
})
```

### arrays.flat(list) → list
Achata um nível de listas aninhadas.
```fig
arrays.flat([[1, 2], [3, 4], [5]])   # [1, 2, 3, 4, 5]
```

### arrays.flatMap(list, fn) → list
`map` seguido de `flat`.
```fig
arrays.flatMap([1, 2, 3], fn(x) { [x, x * 10] })  # [1, 10, 2, 20, 3, 30]
```

---

## Ordenação

### arrays.sort(list, fn?) → null
Ordena a lista in-place. Comparador opcional `fn(a, b)` retorna int (negativo, zero, positivo).
```fig
let a = [3, 1, 2]
arrays.sort(a)
print(a)                                          # [1, 2, 3]
arrays.sort(a, fn(a, b) { b - a })
print(a)                                          # [3, 2, 1]
```

### arrays.reverse(list) → null
Inverte a lista in-place.
```fig
let a = [1, 2, 3]
arrays.reverse(a)
print(a)                    # [3, 2, 1]
```

---

## Fatiamento e Combinação

### arrays.slice(list, start, end?) → list
Cria nova lista com elementos de `start` até `end` (exclusivo). Sem `end`, vai até o final.
```fig
arrays.slice([10, 20, 30, 40], 1, 3)    # [20, 30]
arrays.slice([10, 20, 30, 40], 2)       # [30, 40]
```

### arrays.concat(list1, list2) → list
Cria nova lista combinando duas.
```fig
arrays.concat([1, 2], [3, 4])           # [1, 2, 3, 4]
```

### arrays.join(list, separator?) → string
Junta elementos em string com separador (padrão `","`)
```fig
arrays.join(["a", "b", "c"], "-")       # "a-b-c"
arrays.join([1, 2, 3])                  # "1,2,3"
```

### arrays.zip(list1, list2) → list
Combina duas listas em pares. Trunca no menor tamanho.
```fig
arrays.zip([1, 2, 3], ["a", "b", "c"])  # [[1, "a"], [2, "b"], [3, "c"]]
```

### arrays.chunk(list, size) → list
Divide em sublistas de tamanho fixo.
```fig
arrays.chunk([1, 2, 3, 4, 5], 2)        # [[1, 2], [3, 4], [5]]
```

---

## Predicados (Verificação)

### arrays.every(list, fn) → bool
Retorna `true` se `fn(el)` é truthy para **todos** os elementos.
```fig
arrays.every([2, 4, 6], fn(x) { x % 2 == 0 })    # true
```

### arrays.some(list, fn) → bool
Retorna `true` se `fn(el)` é truthy para **pelo menos um** elemento.
```fig
arrays.some([1, 3, 4], fn(x) { x % 2 == 0 })     # true
```

---

## Conjuntos

### arrays.unique(list) → null
Remove duplicatas in-place, preservando a ordem.
```fig
let a = [1, 2, 2, 3, 1]
arrays.unique(a)
print(a)                                # [1, 2, 3]
```

### arrays.diff(list1, list2) → list
Elementos em `list1` que não estão em `list2`.
```fig
arrays.diff([1, 2, 3, 4], [2, 4])       # [1, 3]
```

### arrays.intersect(list1, list2) → list
Elementos presentes em ambas.
```fig
arrays.intersect([1, 2, 3], [2, 3, 4])  # [2, 3]
```

---

## Cópia

### arrays.clone(list) → list
Cópia rasa da lista.
```fig
let a = [1, 2, 3]
let b = arrays.clone(a)
arrays.push(b, 4)
# a = [1, 2, 3], b = [1, 2, 3, 4]
```

---

## Matemática

### arrays.sum(list) → number
Soma todos os elementos numéricos.
```fig
arrays.sum([1, 2, 3, 4])    # 10
```

### arrays.min(list) → value
Retorna o menor valor.
```fig
arrays.min([5, 2, 8, 1])    # 1
```

### arrays.max(list) → value
Retorna o maior valor.
```fig
arrays.max([5, 2, 8, 1])    # 8
```

---

## Resumo

| Categoria       | Funções |
|----------------|---------|
| Acesso         | `len`, `get`, `first`, `last`, `isEmpty` |
| Adição/Remoção | `push`, `pop`, `unshift`, `shift`, `insert`, `remove`, `clear` |
| Busca          | `indexOf`, `lastIndexOf`, `contains`, `find`, `findIndex`, `count` |
| Transformação  | `map`, `filter`, `reduce`, `forEach`, `flat`, `flatMap` |
| Ordenação      | `sort`, `reverse` |
| Fatiamento     | `slice`, `concat`, `join`, `zip`, `chunk` |
| Predicados     | `every`, `some` |
| Conjuntos      | `unique`, `diff`, `intersect` |
| Cópia          | `clone` |
| Matemática     | `sum`, `min`, `max` |

**Total: 38 funções**
