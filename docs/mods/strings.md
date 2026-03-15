# use strings

Módulo para manipulação de strings.

```fig
use strings
```

---

## Case (maiúsculas/minúsculas)

### strings.upper(str) → string

Converte todos os caracteres para maiúsculas.

```fig
print(strings.upper("hello"))  # "HELLO"
```

### strings.lower(str) → string

Converte todos os caracteres para minúsculas.

```fig
print(strings.lower("HELLO"))  # "hello"
```

### strings.capitalize(str) → string

Converte para minúsculas e deixa o primeiro caractere em maiúscula.

```fig
print(strings.capitalize("hello world"))  # "Hello world"
```

---

## Trim (remoção de espaços)

### strings.trim(str) → string

Remove espaços em branco do início e fim.

```fig
print(strings.trim("  hello  "))  # "hello"
```

### strings.trimStart(str) → string

Remove espaços em branco do início.

```fig
print(strings.trimStart("  hello  "))  # "hello  "
```

### strings.trimEnd(str) → string

Remove espaços em branco do fim.

```fig
print(strings.trimEnd("  hello  "))  # "  hello"
```

---

## Busca

### strings.contains(str, substr) → bool

Verifica se `str` contém `substr`.

```fig
print(strings.contains("hello world", "world"))  # true
```

### strings.startsWith(str, prefix) → bool

Verifica se `str` começa com `prefix`.

```fig
print(strings.startsWith("hello", "hel"))  # true
```

### strings.endsWith(str, suffix) → bool

Verifica se `str` termina com `suffix`.

```fig
print(strings.endsWith("hello", "llo"))  # true
```

### strings.indexOf(str, substr) → int

Retorna o índice da primeira ocorrência de `substr`, ou `-1` se não encontrar.

```fig
print(strings.indexOf("hello world", "world"))  # 6
```

### strings.lastIndexOf(str, substr) → int

Retorna o índice da última ocorrência de `substr`, ou `-1`.

```fig
print(strings.lastIndexOf("abcabc", "abc"))  # 3
```

### strings.count(str, substr) → int

Conta quantas vezes `substr` aparece em `str` (sem sobreposição).

```fig
print(strings.count("banana", "an"))  # 2
```

---

## Extração

### strings.charAt(str, index) → string

Retorna o caractere na posição `index`. Aceita índices negativos.

```fig
print(strings.charAt("hello", 0))   # "h"
print(strings.charAt("hello", -1))  # "o"
```

### strings.slice(str, start, end?) → string

Retorna uma substring de `start` até `end` (exclusivo). Aceita índices negativos.

```fig
print(strings.slice("hello world", 6))      # "world"
print(strings.slice("hello world", 0, 5))   # "hello"
print(strings.slice("hello", -3))            # "llo"
```

### strings.len(str) → int

Retorna o comprimento da string.

```fig
print(strings.len("hello"))  # 5
```

---

## Transformação

### strings.replace(str, old, new) → string

Substitui a **primeira** ocorrência de `old` por `new`.

```fig
print(strings.replace("hello world", "world", "fig"))  # "hello fig"
```

### strings.replaceAll(str, old, new) → string

Substitui **todas** as ocorrências de `old` por `new`.

```fig
print(strings.replaceAll("abcabc", "abc", "x"))  # "xx"
```

### strings.repeat(str, n) → string

Repete `str` a quantidade `n` de vezes.

```fig
print(strings.repeat("ha", 3))  # "hahaha"
```

### strings.reverse(str) → string

Inverte a string.

```fig
print(strings.reverse("hello"))  # "olleh"
```

### strings.padStart(str, len, fill?) → string

Preenche o início da string até atingir `len` caracteres. O caractere de preenchimento padrão é espaço.

```fig
print(strings.padStart("42", 5, "0"))  # "00042"
```

### strings.padEnd(str, len, fill?) → string

Preenche o fim da string até atingir `len` caracteres.

```fig
print(strings.padEnd("hi", 5, "."))  # "hi..."
```

---

## Split / Join

### strings.split(str, sep) → list

Divide a string por `sep`. Se `sep` for `""`, divide em caracteres individuais.

```fig
print(strings.split("a,b,c", ","))   # ["a", "b", "c"]
print(strings.split("abc", ""))      # ["a", "b", "c"]
```

### strings.join(list, sep) → string

Junta os elementos da lista em uma string, separados por `sep`.

```fig
print(strings.join(["hello", "world"], " "))  # "hello world"
```

### strings.chars(str) → list

Converte a string em uma lista de caracteres.

```fig
print(strings.chars("fig"))  # ["f", "i", "g"]
```

---

## Resumo

| Função | Retorno | Descrição |
|--------|---------|-----------|
| `upper(str)` | `string` | Maiúsculas |
| `lower(str)` | `string` | Minúsculas |
| `capitalize(str)` | `string` | Primeira letra maiúscula |
| `trim(str)` | `string` | Remove espaços início/fim |
| `trimStart(str)` | `string` | Remove espaços do início |
| `trimEnd(str)` | `string` | Remove espaços do fim |
| `contains(str, sub)` | `bool` | Contém substring |
| `startsWith(str, pfx)` | `bool` | Começa com prefixo |
| `endsWith(str, sfx)` | `bool` | Termina com sufixo |
| `indexOf(str, sub)` | `int` | Índice da primeira ocorrência |
| `lastIndexOf(str, sub)` | `int` | Índice da última ocorrência |
| `count(str, sub)` | `int` | Conta ocorrências |
| `charAt(str, idx)` | `string` | Caractere na posição |
| `slice(str, start, end?)` | `string` | Substring |
| `len(str)` | `int` | Comprimento |
| `replace(str, old, new)` | `string` | Substitui primeira |
| `replaceAll(str, old, new)` | `string` | Substitui todas |
| `repeat(str, n)` | `string` | Repete N vezes |
| `reverse(str)` | `string` | Inverte |
| `padStart(str, len, fill?)` | `string` | Preenche início |
| `padEnd(str, len, fill?)` | `string` | Preenche fim |
| `split(str, sep)` | `list` | Divide por separador |
| `join(list, sep)` | `string` | Junta com separador |
| `chars(str)` | `list` | Lista de caracteres |
