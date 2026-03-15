# use csv

Módulo para leitura, escrita e manipulação de dados CSV (Comma-Separated Values). Compatível com RFC 4180.

```fig
use csv
```

---

## Opções

Todas as funções aceitam um argumento opcional `opts` (objeto) para customizar o delimitador e o caractere de aspas:

| Campo       | Tipo   | Padrão | Descrição                  |
|-------------|--------|--------|----------------------------|
| `delimiter` | string | `","`  | Separador de campos        |
| `quote`     | string | `"\""` | Caractere de encapsulamento|

```fig
# CSV com ponto e vírgula
let rows = csv.parse("a;b;c\n1;2;3", { delimiter: ";" })
```

---

## Parsing

### csv.parse(str) → list
### csv.parse(str, opts) → list

Converte uma string CSV em uma lista de listas. Cada linha vira uma lista de strings.

```fig
let data = "name,age,city\nAlice,25,SP\nBob,30,RJ"
let rows = csv.parse(data)
print(rows[0])  # ["name", "age", "city"]
print(rows[1])  # ["Alice", "25", "SP"]
```

Suporta campos com aspas, aspas escapadas (duplicadas) e quebras de linha dentro de campos:

```fig
let q = "name,desc\nAlice,\"hello, world\"\nBob,\"he said \"\"hi\"\"\""
let rows = csv.parse(q)
print(rows[1])  # ["Alice", "hello, world"]
print(rows[2])  # ["Bob", "he said \"hi\""]
```

### csv.parseWithHeader(str) → list
### csv.parseWithHeader(str, opts) → list

Converte uma string CSV em uma lista de objetos. A primeira linha é usada como cabeçalho (chaves dos objetos).

```fig
let data = "name,age,city\nAlice,25,SP\nBob,30,RJ"
let objs = csv.parseWithHeader(data)
print(objs[0])        # {name: "Alice", age: "25", city: "SP"}
print(objs[0].name)   # Alice
print(objs[1].city)   # RJ
```

---

## Stringificação

### csv.stringify(rows) → string
### csv.stringify(rows, opts) → string

Converte uma lista de listas em uma string CSV. Campos que contêm o delimitador, aspas ou quebras de linha são automaticamente encapsulados.

```fig
let rows = [["name", "age"], ["Alice", "25"], ["Bob", "30"]]
let out = csv.stringify(rows)
print(out)
# name,age
# Alice,25
# Bob,30
```

### csv.stringifyWithHeader(objs) → string
### csv.stringifyWithHeader(objs, opts) → string

Converte uma lista de objetos em uma string CSV. As chaves do primeiro objeto são usadas como cabeçalho.

```fig
let objs = [{ name: "Alice", age: 25 }, { name: "Bob", age: 30 }]
let out = csv.stringifyWithHeader(objs)
print(out)
# name,age
# Alice,25
# Bob,30
```

---

## Arquivo

### csv.readFile(path) → list
### csv.readFile(path, opts) → list

Lê um arquivo CSV e retorna uma lista de listas (igual a `csv.parse`).

```fig
let rows = csv.readFile("data.csv")
print(rows[0])  # cabeçalho
print(rows[1])  # primeira linha de dados
```

### csv.writeFile(path, rows) → bool
### csv.writeFile(path, rows, opts) → bool

Escreve uma lista de listas em um arquivo CSV. Retorna `true` em caso de sucesso.

```fig
let data = [["id", "product", "price"], ["1", "Apple", "3.50"], ["2", "Banana", "2.00"]]
let ok = csv.writeFile("products.csv", data)
print(ok)  # true
```

---

## Utilitários

### csv.headers(str) → list
### csv.headers(str, opts) → list

Retorna apenas a primeira linha (cabeçalho) como uma lista de strings.

```fig
let h = csv.headers("name,age,city\nAlice,25,SP")
print(h)  # ["name", "age", "city"]
```

### csv.count(str) → int
### csv.count(str, opts) → int

Retorna o número total de linhas no CSV (incluindo o cabeçalho).

```fig
let c = csv.count("name,age\nAlice,25\nBob,30")
print(c)  # 3
```

---

## Resumo

| Função               | Args     | Retorno  | Descrição                          |
|----------------------|----------|----------|------------------------------------|
| `parse`              | 1–2      | list     | CSV string → lista de listas       |
| `parseWithHeader`    | 1–2      | list     | CSV string → lista de objetos      |
| `stringify`          | 1–2      | string   | Lista de listas → CSV string       |
| `stringifyWithHeader`| 1–2      | string   | Lista de objetos → CSV string      |
| `readFile`           | 1–2      | list     | Lê arquivo CSV                     |
| `writeFile`          | 2–3      | bool     | Escreve arquivo CSV                |
| `headers`            | 1–2      | list     | Extrai cabeçalho                   |
| `count`              | 1–2      | int      | Conta linhas                       |
