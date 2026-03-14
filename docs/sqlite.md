# use sqlite

Módulo para trabalhar com bancos de dados SQLite diretamente em FigC. Oferece conexão, execução de queries, prepared statements, transações, introspecção de schema e backup.

```fig
use sqlite
```

---

## Conexão

### sqlite.open(path) → db

Abre (ou cria) um banco de dados SQLite no caminho especificado. Retorna um objeto `db` que deve ser passado para as demais funções. Por padrão, ativa WAL mode e foreign keys.

```fig
let db = sqlite.open("meu_banco.db")
```

### sqlite.inMemory() → db

Atalho para abrir um banco de dados em memória (`:memory:`). Ideal para testes e dados temporários.

```fig
let db = sqlite.inMemory()
```

### sqlite.close(db) → null

Fecha a conexão com o banco de dados.

```fig
sqlite.close(db)
```

---

## Execução de queries

### sqlite.exec(db, sql) → list

Executa SQL bruto (pode conter múltiplos statements separados por `;`). Retorna uma lista de objetos — um por linha de resultado. Valores são sempre strings (limitação do `sqlite3_exec`).

```fig
sqlite.exec(db, "CREATE TABLE users (id INTEGER PRIMARY KEY, name TEXT, age INTEGER)")
sqlite.exec(db, "INSERT INTO users VALUES (1, 'Alice', 25); INSERT INTO users VALUES (2, 'Bob', 30)")

let rows = sqlite.exec(db, "SELECT * FROM users")
print(rows)  # [{id: "1", name: "Alice", age: "25"}, ...]
```

### sqlite.query(db, sql, params?) → list

Executa uma query SELECT com prepared statement. Retorna uma lista de objetos com os nomes das colunas como chaves. Suporta binding de parâmetros via lista.

```fig
let all = sqlite.query(db, "SELECT * FROM users ORDER BY id")
for row in all {
    print(row.name, row.age)
}

# com parâmetros
let older = sqlite.query(db, "SELECT * FROM users WHERE age >= ?", [28])
```

### sqlite.queryOne(db, sql, params?) → object | null

Como `query()`, mas retorna apenas a primeira linha (ou `null` se não houver resultados).

```fig
let user = sqlite.queryOne(db, "SELECT * FROM users WHERE id = ?", [1])
print(user.name)  # Alice

let nope = sqlite.queryOne(db, "SELECT * FROM users WHERE id = ?", [999])
print(nope)  # null
```

### sqlite.run(db, sql, params?) → object

Para INSERT, UPDATE e DELETE. Retorna um objeto com `changes` (linhas afetadas) e `lastId` (último id inserido).

```fig
let r = sqlite.run(db, "INSERT INTO users VALUES (?, ?, ?)", [3, "Carlos", 28])
print(r.changes)  # 1
print(r.lastId)   # 3

let u = sqlite.run(db, "UPDATE users SET age = ? WHERE name = ?", [31, "Bob"])
print(u.changes)  # 1
```

---

## Prepared statements

Para controle fino sobre a execução de queries, você pode usar prepared statements manualmente.

### sqlite.prepare(db, sql) → stmt

Prepara um statement SQL para execução posterior.

```fig
let stmt = sqlite.prepare(db, "SELECT name, age FROM users WHERE age > ?")
```

### sqlite.bind(stmt, params) → bool

Associa parâmetros ao statement (reseta automaticamente o statement antes de vincular).

```fig
sqlite.bind(stmt, [25])
```

### sqlite.step(stmt) → object | null

Avança para a próxima linha. Retorna um objeto com os dados da linha, ou `null` quando não houver mais linhas.

```fig
let row = sqlite.step(stmt)
while row != null {
    print(row.name, row.age)
    row = sqlite.step(stmt)
}
```

### sqlite.reset(stmt) → null

Reseta o statement para ser re-executado com novos parâmetros.

```fig
sqlite.reset(stmt)
sqlite.bind(stmt, [30])
```

### sqlite.finalize(stmt) → null

Libera os recursos do statement. Deve ser chamado quando o statement não for mais necessário.

```fig
sqlite.finalize(stmt)
```

---

## Transações

### sqlite.begin(db) → bool

Inicia uma transação explícita.

```fig
sqlite.begin(db)
```

### sqlite.commit(db) → bool

Finaliza e confirma a transação atual.

```fig
sqlite.commit(db)
```

### sqlite.rollback(db) → bool

Desfaz todas as alterações da transação atual.

```fig
sqlite.begin(db)
sqlite.run(db, "INSERT INTO users VALUES (?, ?, ?)", [10, "Temp", 99])
sqlite.rollback(db)
# o INSERT foi desfeito
```

---

## Informação

### sqlite.error(db) → string

Retorna a mensagem de erro mais recente do SQLite.

```fig
print(sqlite.error(db))  # "not an error" (quando tudo ok)
```

### sqlite.changes(db) → int

Retorna o número de linhas afetadas pela última operação.

```fig
sqlite.run(db, "DELETE FROM users WHERE age < ?", [18])
print(sqlite.changes(db))
```

### sqlite.lastId(db) → int

Retorna o rowid da última inserção.

```fig
sqlite.run(db, "INSERT INTO users VALUES (?, ?, ?)", [4, "Diana", 22])
print(sqlite.lastId(db))  # 4
```

### sqlite.totalChanges(db) → int

Retorna o total de linhas modificadas desde que a conexão foi aberta.

```fig
print(sqlite.totalChanges(db))
```

### sqlite.version() → string

Retorna a versão da biblioteca SQLite.

```fig
print(sqlite.version())  # ex: "3.52.0"
```

### sqlite.isAutocommit(db) → bool

Retorna `true` se o banco está em modo autocommit (sem transação ativa), `false` se há uma transação em andamento.

```fig
print(sqlite.isAutocommit(db))  # true
sqlite.begin(db)
print(sqlite.isAutocommit(db))  # false
sqlite.commit(db)
```

---

## Introspecção de schema

### sqlite.exists(db, sql, params?) → bool

Retorna `true` se a query retorna ao menos uma linha.

```fig
let has = sqlite.exists(db, "SELECT 1 FROM users WHERE name = ?", ["Alice"])
print(has)  # true
```

### sqlite.tableExists(db, name) → bool

Verifica se uma tabela existe no banco.

```fig
print(sqlite.tableExists(db, "users"))    # true
print(sqlite.tableExists(db, "orders"))   # false
```

### sqlite.tables(db) → list

Retorna uma lista com os nomes de todas as tabelas (exclui tabelas internas do SQLite).

```fig
let tbls = sqlite.tables(db)
print(tbls)  # ["users"]
```

### sqlite.columns(db, table) → list

Retorna uma lista de objetos descrevendo cada coluna da tabela. Cada objeto contém `name`, `type`, `notnull` e `pk`.

```fig
let cols = sqlite.columns(db, "users")
for col in cols {
    print(col.name, col.type, col.notnull, col.pk)
}
# id       INTEGER false true
# name     TEXT    false false
# age      INTEGER false false
```

### sqlite.count(db, table) → int

Retorna o número de linhas na tabela.

```fig
print(sqlite.count(db, "users"))  # 3
```

---

## Utilitário

### sqlite.backup(db, path) → bool

Salva o banco de dados atual (incluindo in-memory) em um arquivo. Útil para persistir bancos em memória ou criar cópias de segurança.

```fig
let db = sqlite.inMemory()
# ... popula o banco ...
sqlite.backup(db, "backup.db")
```

---

## Binding de parâmetros

As funções `query`, `queryOne`, `run` e `exists` aceitam um terceiro argumento opcional: uma lista de parâmetros que serão vinculados aos `?` na query SQL (por posição).

Tipos suportados no binding:

| Tipo FigC  | Tipo SQLite |
|------------|-------------|
| `int`      | INTEGER     |
| `float`    | REAL        |
| `string`   | TEXT        |
| `bool`     | INTEGER (0/1) |
| `null`     | NULL        |

```fig
sqlite.query(db, "SELECT * FROM users WHERE name = ? AND age > ?", ["Alice", 20])
```

---

## Mapeamento de tipos (retorno)

Quando SQLite retorna dados, os tipos são mapeados automaticamente:

| Tipo SQLite   | Tipo FigC           |
|---------------|---------------------|
| INTEGER       | `int`               |
| REAL          | `float`             |
| TEXT          | `string`            |
| BLOB          | `list` (de bytes)   |
| NULL          | `null`              |

---

## Exemplo completo

```fig
use sqlite

# criar banco em memória
let db = sqlite.inMemory()

# criar tabela
sqlite.exec(db, "CREATE TABLE products (id INTEGER PRIMARY KEY, name TEXT, price REAL)")

# inserir dados
sqlite.run(db, "INSERT INTO products VALUES (?, ?, ?)", [1, "Notebook", 3500.0])
sqlite.run(db, "INSERT INTO products VALUES (?, ?, ?)", [2, "Mouse", 89.90])
sqlite.run(db, "INSERT INTO products VALUES (?, ?, ?)", [3, "Teclado", 199.90])

# consultar
let all = sqlite.query(db, "SELECT * FROM products ORDER BY price DESC")
for p in all {
    print(f"{p.name}: R$ {p.price}")
}

# consultar um
let cheap = sqlite.queryOne(db, "SELECT * FROM products WHERE price < ? ORDER BY price", [100.0])
print(f"Mais barato: {cheap.name}")

# transação
sqlite.begin(db)
sqlite.run(db, "UPDATE products SET price = price * 1.1")
sqlite.commit(db)

# introspecção
print("Tabelas:", sqlite.tables(db))
print("Total:", sqlite.count(db, "products"))

# backup
sqlite.backup(db, "produtos.db")

# fechar
sqlite.close(db)
```

---

## Resumo

| Função                              | Descrição                                       |
|-------------------------------------|-------------------------------------------------|
| `sqlite.open(path)`                 | Abre/cria banco de dados                        |
| `sqlite.close(db)`                  | Fecha conexão                                   |
| `sqlite.inMemory()`                 | Banco de dados em memória                       |
| `sqlite.exec(db, sql)`              | Executa SQL bruto                               |
| `sqlite.query(db, sql, params?)`    | SELECT com prepared statement                   |
| `sqlite.queryOne(db, sql, params?)` | Retorna primeira linha ou null                  |
| `sqlite.run(db, sql, params?)`      | INSERT/UPDATE/DELETE → {changes, lastId}        |
| `sqlite.prepare(db, sql)`           | Prepara statement                               |
| `sqlite.bind(stmt, params)`         | Vincula parâmetros ao statement                 |
| `sqlite.step(stmt)`                 | Próxima linha ou null                           |
| `sqlite.finalize(stmt)`             | Libera statement                                |
| `sqlite.reset(stmt)`                | Reseta statement para reuso                     |
| `sqlite.begin(db)`                  | Inicia transação                                |
| `sqlite.commit(db)`                 | Confirma transação                              |
| `sqlite.rollback(db)`               | Desfaz transação                                |
| `sqlite.error(db)`                  | Mensagem de erro                                |
| `sqlite.changes(db)`                | Linhas afetadas pela última operação            |
| `sqlite.lastId(db)`                 | Último rowid inserido                           |
| `sqlite.totalChanges(db)`           | Total de linhas modificadas na conexão          |
| `sqlite.version()`                  | Versão do SQLite                                |
| `sqlite.isAutocommit(db)`           | Verifica se está em autocommit                  |
| `sqlite.exists(db, sql, params?)`   | Verifica se query retorna resultado             |
| `sqlite.tableExists(db, name)`      | Verifica se tabela existe                       |
| `sqlite.tables(db)`                 | Lista tabelas                                   |
| `sqlite.columns(db, table)`         | Lista colunas com metadados                     |
| `sqlite.count(db, table)`           | Conta linhas na tabela                          |
| `sqlite.backup(db, path)`           | Salva banco em arquivo                          |
