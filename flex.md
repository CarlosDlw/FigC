# flex — Fig Lex

Biblioteca builtin para criação de lexers e parsers em FigC.

```fig
use flex
```

---

## Visão Geral

O `flex` dá ao usuário controle total sobre o processo de lexing e parsing,
mas oferece helpers poderosos para eliminar boilerplate. O usuário define
as regras; o flex cuida da mecânica.

Três camadas independentes:
1. **Scanner** — iteração de caracteres com lookahead e consumo
2. **Lexer** — tokenização baseada em regras
3. **Parser** — parsing com token stream, precedência e construção de AST

Cada camada pode ser usada sozinha ou combinada.

---

## 1. Scanner — Iteração de Caracteres

Nível mais baixo. Lê caractere por caractere com controle preciso.

### Criar

```fig
let sc = flex.scanner("let x = 42 + y")
```

### Propriedades

| Propriedade    | Tipo   | Descrição                              |
|----------------|--------|----------------------------------------|
| `sc.src`       | string | Código-fonte original                  |
| `sc.pos`       | int    | Posição atual (índice do caractere)    |
| `sc.line`      | int    | Linha atual (1-based)                  |
| `sc.col`       | int    | Coluna atual (1-based)                 |
| `sc.len`       | int    | Tamanho total da source                |

### Métodos

| Método                         | Retorno  | Descrição                                                    |
|--------------------------------|----------|--------------------------------------------------------------|
| `sc.peek()`                    | string   | Caractere atual sem avançar. `""` se fim.                    |
| `sc.peek_at(n)`                | string   | Caractere `n` posições à frente (0 = atual). `""` se fim.   |
| `sc.advance()`                 | string   | Consome e retorna o caractere atual.                         |
| `sc.advance_n(n)`              | string   | Consome `n` caracteres, retorna o trecho.                    |
| `sc.match(expected)`           | bool     | Se atual == expected, avança e retorna true.                 |
| `sc.match_str(str)`            | bool     | Se os próximos chars == str, avança todos e retorna true.    |
| `sc.skip_while(fn)`            | int      | Avança enquanto fn(char) retorna true. Retorna quantos pulou.|
| `sc.take_while(fn)`            | string   | Consome enquanto fn(char) retorna true. Retorna o trecho.    |
| `sc.skip_until(char)`          | int      | Avança até encontrar char (sem consumi-lo). Retorna quantos. |
| `sc.take_until(char)`          | string   | Consome até encontrar char (sem consumi-lo). Retorna trecho. |
| `sc.is_eof()`                  | bool     | Chegou ao fim da source?                                     |
| `sc.rest()`                    | string   | Retorna o restante da source (de pos até o fim).             |
| `sc.slice(start, end)`         | string   | Fatia da source original por índice.                         |
| `sc.mark()`                    | int      | Retorna pos atual (para fazer slice depois).                 |
| `sc.since(mark)`               | string   | Retorna trecho de `mark` até `pos` atual.                   |
| `sc.reset()`                   | null     | Volta pos para 0, line para 1, col para 1.                  |

---

## 2. Lexer — Tokenização

Transforma source em stream de tokens usando regras definidas pelo usuário.

### Criar

```fig
let lex = flex.lexer("let x = 42 + y")
```

### Tokens

Tokens são objetos com forma fixa:

```fig
{
    type:   "NUMBER",      # string — tipo definido pelo usuário
    value:  "42",          # string — texto original do token
    line:   1,             # int — linha (1-based)
    col:    11,            # int — coluna (1-based)
    pos:    10             # int — offset absoluto na source
}
```

### Definir Regras

Cada regra tem um nome (tipo do token) e um matcher.
Matchers podem ser: string literal, lista de strings (keywords), ou função.

```fig
# Literal exato
lex.rule("PLUS", "+")
lex.rule("ARROW", "->")

# Lista — match por qualquer uma (word boundary automático)
lex.rule("KEYWORD", ["let", "fn", "if", "else", "while", "for", "return"])

# Função — controle total, recebe scanner, retorna string ou null
lex.rule("NUMBER", fn(sc) {
    if (!flex.is_digit(sc.peek())) return null
    let start = sc.mark()
    sc.skip_while(flex.is_digit)
    if (sc.peek() == "." && flex.is_digit(sc.peek_at(1))) {
        sc.advance()  # pula o "."
        sc.skip_while(flex.is_digit)
    }
    return sc.since(start)
})

# Função retornando null = "não matchei, tente a próxima regra"
lex.rule("IDENT", fn(sc) {
    if (!flex.is_alpha(sc.peek()) && sc.peek() != "_") return null
    return sc.take_while(fn(c) { return flex.is_alnum(c) || c == "_" })
})

lex.rule("STRING", fn(sc) {
    let quote = sc.peek()
    if (quote != "\"" && quote != "'") return null
    sc.advance()
    let start = sc.mark()
    while (!sc.is_eof() && sc.peek() != quote) {
        if (sc.peek() == "\\") sc.advance()  # escape
        sc.advance()
    }
    let val = sc.since(start)
    sc.advance()  # fecha quote
    return val
})
```

### Regras Especiais

```fig
# Ignorar padrões (whitespace, comentários) — consome mas não gera token
lex.skip(fn(sc) {
    return flex.is_space(sc.peek())
})

lex.skip(fn(sc) {
    if (!sc.match_str("//")) return false
    sc.skip_until("\n")
    return true
})

# Erro customizado para caracteres inesperados (opcional)
lex.on_error(fn(sc) {
    let c = sc.advance()
    throw(f"unexpected character '{c}' at {sc.line}:{sc.col}")
})
```

### Consumir Tokens

| Método                         | Retorno       | Descrição                                                    |
|--------------------------------|---------------|--------------------------------------------------------------|
| `lex.next()`                   | object\|null  | Consome e retorna o próximo token. null se EOF.              |
| `lex.peek()`                   | object\|null  | Próximo token sem consumir.                                  |
| `lex.peek_at(n)`               | object\|null  | Token `n` posições à frente (0 = próximo).                   |
| `lex.expect(type)`             | object        | Consome e retorna; throw se tipo não bate.                   |
| `lex.expect_value(type, val)`  | object        | Consome e retorna; throw se tipo OU valor não batem.         |
| `lex.match(type)`              | object\|null  | Se próximo é do tipo, consome e retorna. Senão null.         |
| `lex.match_any(types)`         | object\|null  | Match contra lista de tipos.                                 |
| `lex.is_eof()`                 | bool          | Não há mais tokens?                                          |
| `lex.all()`                    | list          | Tokeniza tudo de uma vez e retorna lista de tokens.          |
| `lex.reset()`                  | null          | Volta ao início da source.                                   |
| `lex.collect()`                | list          | **Alias** de all().                                          |

### Propriedades do Lexer

| Propriedade    | Tipo     | Descrição                        |
|----------------|----------|----------------------------------|
| `lex.scanner`  | object   | Scanner interno (acessível)      |
| `lex.pos`      | int      | Posição no stream de tokens      |

---

## 3. Parser — Parsing de Token Streams

Constrói ASTs ou qualquer estrutura a partir do token stream.
Usa Pratt parsing (precedência) como base, mas com controle total.

### Criar

```fig
# A partir de um lexer configurado
let parser = flex.parser(lex)
```

### Registrar Parselets

O parser usa o modelo **Pratt**: cada tipo de token pode ter um **prefix parselet**
(quando aparece no início de uma expressão) e/ou um **infix parselet**
(quando aparece depois de uma expressão à esquerda).

```fig
# Prefix: literais, identificadores, unários, agrupamento
parser.prefix("NUMBER", fn(p, token) {
    return {type: "Literal", value: int(token.value)}
})

parser.prefix("IDENT", fn(p, token) {
    return {type: "Identifier", name: token.value}
})

parser.prefix("MINUS", fn(p, token) {
    let operand = p.expr(70)  # precedência de unário
    return {type: "UnaryExpr", op: "-", operand: operand}
})

parser.prefix("LPAREN", fn(p, token) {
    let inner = p.expr(0)
    p.expect("RPAREN")
    return inner
})

# Infix: operadores binários
parser.infix("PLUS",  10, fn(p, left, token) {
    let right = p.expr(10)
    return {type: "BinaryExpr", op: "+", left: left, right: right}
})

parser.infix("STAR",  20, fn(p, left, token) {
    let right = p.expr(20)
    return {type: "BinaryExpr", op: "*", left: left, right: right}
})

# Infix right-associative (exponenciação)
parser.infix_right("POWER", 30, fn(p, left, token) {
    let right = p.expr(29)  # menor precedência = right-associative
    return {type: "BinaryExpr", op: "^", left: left, right: right}
})

# Postfix
parser.postfix("BANG", 80, fn(p, left, token) {
    return {type: "PostfixExpr", op: "!", operand: left}
})
```

### Registrar Statements

```fig
parser.stmt("KEYWORD", "let", fn(p) {
    let name = p.expect("IDENT")
    p.expect("EQUALS")
    let value = p.expr(0)
    return {type: "LetDecl", name: name.value, value: value}
})

parser.stmt("KEYWORD", "if", fn(p) {
    p.expect("LPAREN")
    let cond = p.expr(0)
    p.expect("RPAREN")
    let body = p.block()
    let else_body = null
    if (p.match_value("KEYWORD", "else")) {
        else_body = p.block()
    }
    return {type: "IfStmt", cond: cond, body: body, else_body: else_body}
})
```

### Métodos do Parser

| Método                             | Retorno       | Descrição                                                      |
|------------------------------------|---------------|----------------------------------------------------------------|
| `p.expr(min_prec)`                 | object        | Parse expressão com precedência mínima (Pratt).                |
| `p.stmt()`                        | object        | Parse um statement (tenta stmt rules, depois expr como stmt).  |
| `p.block()`                        | list          | Espera `{`, parseia statements até `}`, retorna lista.         |
| `p.parse()`                        | list          | Parseia tudo (lista de statements/exprs até EOF).              |
| `p.expect(type)`                   | object        | Consome token; throw se tipo não bate.                         |
| `p.expect_value(type, val)`        | object        | Consome token; throw se tipo ou valor não batem.               |
| `p.match(type)`                    | object\|null  | Se próximo token é do tipo, consome. Senão null.               |
| `p.match_value(type, val)`         | object\|null  | Match por tipo E valor.                                        |
| `p.match_any(types)`               | object\|null  | Match contra lista de tipos.                                   |
| `p.peek()`                         | object\|null  | Próximo token sem consumir.                                    |
| `p.peek_is(type)`                  | bool          | Próximo token é do tipo?                                       |
| `p.peek_is_value(type, val)`       | bool          | Próximo token é do tipo E valor?                               |
| `p.is_eof()`                       | bool          | Sem mais tokens?                                               |
| `p.error(msg)`                     | —             | Throw com informação de posição.                               |
| `p.sep_by(separator_type, fn)`     | list          | Parseia itens separados por token tipo (ex: args por COMMA).   |
| `p.many(fn)`                       | list          | Parseia com fn repetidamente até retornar null.                |
| `p.between(open, close, fn)`       | object        | Espera open, executa fn, espera close.                         |

---

## 4. Helpers — Funções Utilitárias

Funções puras disponíveis diretamente em `flex.*` para classificação e transformação de caracteres.

### Classificação de Caracteres

| Função               | Descrição                            |
|----------------------|--------------------------------------|
| `flex.is_digit(c)`   | `"0"` a `"9"`                        |
| `flex.is_alpha(c)`   | `"a"`-`"z"`, `"A"`-`"Z"`            |
| `flex.is_alnum(c)`   | `is_alpha` ou `is_digit`            |
| `flex.is_space(c)`   | `" "`, `"\t"`, `"\n"`, `"\r"`       |
| `flex.is_upper(c)`   | `"A"` a `"Z"`                        |
| `flex.is_lower(c)`   | `"a"` a `"z"`                        |
| `flex.is_hex(c)`     | `0-9`, `a-f`, `A-F`                 |
| `flex.is_oct(c)`     | `"0"` a `"7"`                        |
| `flex.is_bin(c)`     | `"0"` ou `"1"`                       |
| `flex.is_punct(c)`   | Pontuação ASCII (`!`, `@`, `#`...)   |
| `flex.is_newline(c)` | `"\n"` ou `"\r"`                     |

### Utilidades de String

| Função                         | Descrição                                                |
|--------------------------------|----------------------------------------------------------|
| `flex.char_code(c)`            | Código numérico do caractere.                            |
| `flex.from_code(n)`            | Caractere a partir do código numérico.                   |
| `flex.escape(str)`             | Escapa caracteres especiais (`\n` → `"\\n"`, etc).       |
| `flex.unescape(str)`           | Desescapa (`"\\n"` → `\n`).                              |
| `flex.quote(str)`              | Envolve em aspas com escape interno.                     |

### Criação Rápida de Tokens

| Função                                  | Descrição                                      |
|-----------------------------------------|------------------------------------------------|
| `flex.token(type, value, line, col)`    | Cria um objeto token manualmente.              |

### Error Helpers

| Função                                     | Descrição                                              |
|--------------------------------------------|--------------------------------------------------------|
| `flex.error(msg, line, col)`               | Throw com formato `"[line:col] msg"`.                  |
| `flex.error_unexpected(token)`             | Throw `"unexpected token 'value' at line:col"`.        |
| `flex.error_expected(expected, got)`       | Throw `"expected TYPE but got 'value' at line:col"`.   |

---

## 5. Constantes

| Constante         | Valor    | Descrição                  |
|-------------------|----------|----------------------------|
| `flex.VERSION`    | int      | Versão da biblioteca       |
| `flex.EOF`        | string   | `"EOF"` — tipo de token    |

---

## Exemplo Completo — Calculadora

```fig
use flex

let lex = flex.lexer("(10 + 20) * 3 - 5")

# Regras de tokenização
lex.skip(fn(sc) { return flex.is_space(sc.peek()) })

lex.rule("NUMBER", fn(sc) {
    if (!flex.is_digit(sc.peek())) return null
    return sc.take_while(flex.is_digit)
})

lex.rule("PLUS",   "+")
lex.rule("MINUS",  "-")
lex.rule("STAR",   "*")
lex.rule("SLASH",  "/")
lex.rule("LPAREN", "(")
lex.rule("RPAREN", ")")

# Parser
let p = flex.parser(lex)

p.prefix("NUMBER", fn(p, tok) {
    return {type: "Num", value: int(tok.value)}
})

p.prefix("LPAREN", fn(p, tok) {
    let inner = p.expr(0)
    p.expect("RPAREN")
    return inner
})

p.prefix("MINUS", fn(p, tok) {
    return {type: "Neg", value: p.expr(60)}
})

p.infix("PLUS",  10, fn(p, left, tok) {
    return {type: "Add", left: left, right: p.expr(10)}
})

p.infix("MINUS", 10, fn(p, left, tok) {
    return {type: "Sub", left: left, right: p.expr(10)}
})

p.infix("STAR",  20, fn(p, left, tok) {
    return {type: "Mul", left: left, right: p.expr(20)}
})

p.infix("SLASH", 20, fn(p, left, tok) {
    return {type: "Div", left: left, right: p.expr(20)}
})

let ast = p.expr(0)
print(ast)

# Avaliar a AST
fn eval(node) {
    match (node.type) {
        "Num" => return node.value
        "Add" => return eval(node.left) + eval(node.right)
        "Sub" => return eval(node.left) - eval(node.right)
        "Mul" => return eval(node.left) * eval(node.right)
        "Div" => return eval(node.left) / eval(node.right)
        "Neg" => return -eval(node.value)
    }
}

print(eval(ast))  # 85
```
