# `use regex` — Expressões Regulares

```fig
use regex
```

Funções para busca, validação e manipulação de strings via expressões regulares POSIX estendidas (ERE).

---

## Busca

### regex.test(str, pattern) → bool

Verifica se a string contém um match para o padrão.

```fig
print(regex.test("hello world", "world"))    # true
print(regex.test("hello world", "^world"))   # false
print(regex.test("abc123", "[0-9]+"))        # true
```

### regex.find(str, pattern) → string | null

Retorna o primeiro match encontrado, ou `null`.

```fig
print(regex.find("abc 123 def", "[0-9]+"))   # 123
print(regex.find("hello", "[0-9]+"))         # null
```

### regex.findAll(str, pattern) → list

Retorna uma lista com todos os matches (sem sobreposição).

```fig
print(regex.findAll("a1 b2 c3", "[a-z][0-9]"))
# ["a1", "b2", "c3"]
```

### regex.findIndex(str, pattern) → int

Retorna o índice (0-based) do primeiro match, ou `-1`.

```fig
print(regex.findIndex("hello world", "world"))   # 6
print(regex.findIndex("hello", "xyz"))           # -1
```

### regex.findGroups(str, pattern) → list | null

Retorna uma lista com o match completo e os grupos capturados, ou `null`.

```fig
print(regex.findGroups("2026-03-13", "([0-9]{4})-([0-9]{2})-([0-9]{2})"))
# ["2026-03-13", "2026", "03", "13"]
```

---

## Substituição

### regex.replace(str, pattern, replacement) → string

Substitui a primeira ocorrência do padrão pelo replacement.

```fig
print(regex.replace("hello world", "world", "FigC"))
# hello FigC
```

### regex.replaceAll(str, pattern, replacement) → string

Substitui todas as ocorrências do padrão pelo replacement.

```fig
print(regex.replaceAll("a1 b2 c3", "[0-9]", "X"))
# aX bX cX
```

---

## Divisão

### regex.split(str, pattern) → list

Divide a string usando o padrão como delimitador.

```fig
print(regex.split("one::two:::three", ":+"))
# ["one", "two", "three"]
```

---

## Validação

### regex.isMatch(str, pattern) → bool

Verifica se a string inteira corresponde ao padrão (match completo, ancorado).

```fig
print(regex.isMatch("abc123", "^[a-z]+[0-9]+$"))   # true
print(regex.isMatch("abc123!", "^[a-z]+[0-9]+$"))  # false
```

---

## Utilitários

### regex.count(str, pattern) → int

Conta o número de matches do padrão na string.

```fig
print(regex.count("banana", "a"))     # 3
print(regex.count("abcabc", "abc"))   # 2
```

### regex.escape(str) → string

Escapa caracteres especiais de regex na string.

```fig
print(regex.escape("file.txt (copy)"))
# file\.txt \(copy\)
```
