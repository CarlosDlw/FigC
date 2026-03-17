# use flex — Lexer/Parser toolkit

Módulo para construir scanners, lexers e parsers customizados usando Pratt parsing.

```fig
use flex
```

> Três camadas: Scanner (caractere a caractere), Lexer (tokenização por regras) e Parser (Pratt com prefix/infix/postfix/stmt). Inclui funções auxiliares de classificação de caracteres.

---

## Constantes

### flex.VERSION → int

Versão do módulo.

```fig
print(flex.VERSION)  # 1
```

### flex.EOF → string

Constante que representa fim de entrada.

```fig
print(flex.EOF)  # "EOF"
```

---

## Fábricas

### flex.scanner(src) → object

Cria um scanner para iteração caractere a caractere sobre `src`.

```fig
let sc = flex.scanner("abc")
print(sc.peek())  # "a"
```

### flex.lexer(src) → object

Cria um lexer com scanner interno para tokenizar `src`.

```fig
let lex = flex.lexer("1 + 2")
lex.rule("NUM", fn(sc) {
    if (!flex.is_digit(sc.peek())) { return null }
    return sc.take_while(flex.is_digit)
})
```

### flex.parser(lexer) → object

Cria um parser Pratt a partir de um lexer.

```fig
let p = flex.parser(lex)
p.prefix("NUM", fn(_p, tok) {
    return {type: "Num", value: int(tok.value)}
})
```

---

## Helpers — Classificação de Caracteres

### flex.is_digit(ch) → bool

Retorna `true` se `ch` é um dígito (`0`–`9`).

```fig
print(flex.is_digit("5"))  # true
print(flex.is_digit("a"))  # false
```

### flex.is_alpha(ch) → bool

Retorna `true` se `ch` é uma letra (`a`–`z`, `A`–`Z`).

```fig
print(flex.is_alpha("z"))  # true
print(flex.is_alpha("9"))  # false
```

### flex.is_alnum(ch) → bool

Retorna `true` se `ch` é letra ou dígito.

```fig
print(flex.is_alnum("a"))  # true
print(flex.is_alnum("!"))  # false
```

### flex.is_space(ch) → bool

Retorna `true` se `ch` é espaço em branco (espaço, tab, newline).

```fig
print(flex.is_space(" "))   # true
print(flex.is_space("x"))   # false
```

### flex.is_upper(ch) → bool

Retorna `true` se `ch` é letra maiúscula.

```fig
print(flex.is_upper("A"))  # true
print(flex.is_upper("a"))  # false
```

### flex.is_lower(ch) → bool

Retorna `true` se `ch` é letra minúscula.

```fig
print(flex.is_lower("a"))  # true
print(flex.is_lower("A"))  # false
```

### flex.is_hex(ch) → bool

Retorna `true` se `ch` é dígito hexadecimal (`0`–`9`, `a`–`f`, `A`–`F`).

```fig
print(flex.is_hex("f"))  # true
print(flex.is_hex("g"))  # false
```

### flex.is_punct(ch) → bool

Retorna `true` se `ch` é pontuação.

```fig
print(flex.is_punct("!"))  # true
print(flex.is_punct("a"))  # false
```

### flex.is_newline(ch) → bool

Retorna `true` se `ch` é quebra de linha (`\n` ou `\r`).

```fig
print(flex.is_newline("\n"))  # true
print(flex.is_newline("x"))  # false
```

---

## Helpers — Utilitários

### flex.char_code(ch) → int

Retorna o código numérico (ASCII/byte) do primeiro caractere.

```fig
print(flex.char_code("A"))  # 65
```

### flex.from_code(code) → string

Retorna o caractere correspondente ao código numérico.

```fig
print(flex.from_code(65))  # "A"
```

### flex.token(type, value, line, col, pos?) → object

Cria um objeto token manualmente.

```fig
let tok = flex.token("NUM", "42", 1, 1)
print(tok.type)   # "NUM"
print(tok.value)  # "42"
```

---

## Helpers — Erros

### flex.error(msg, line?, col?) → null

Lança um erro de runtime com mensagem e posição opcional.

```fig
# flex.error("token inválido", 3, 10)
# Erro: [3:10] token inválido
```

### flex.error_unexpected(token) → null

Lança um erro de "token inesperado" com posição extraída do token.

```fig
# flex.error_unexpected(tok)
# Erro: unexpected token '?' at 1:5
```

### flex.error_expected(expected, got_token) → null

Lança um erro de "esperava X, recebeu Y" com posição extraída do token.

```fig
# flex.error_expected("RPAREN", tok)
# Erro: expected 'RPAREN' but got '+' at 1:7
```

---

## Scanner — Propriedades

### sc.src → string

O texto-fonte original.

```fig
let sc = flex.scanner("abc")
print(sc.src)  # "abc"
```

### sc.len → int

Comprimento total do texto-fonte.

```fig
print(sc.len)  # 3
```

### sc.pos → int

Posição atual do cursor (0-indexed).

```fig
print(sc.pos)  # 0
```

### sc.line → int

Linha atual (1-indexed).

```fig
print(sc.line)  # 1
```

### sc.col → int

Coluna atual (1-indexed).

```fig
print(sc.col)  # 1
```

---

## Scanner — Leitura

### sc.peek() → string

Retorna o caractere atual sem avançar. Retorna `""` se EOF.

```fig
let sc = flex.scanner("abc")
print(sc.peek())  # "a"
```

### sc.peek_at(offset) → string

Retorna o caractere na posição `pos + offset` sem avançar.

```fig
let sc = flex.scanner("abc")
print(sc.peek_at(1))  # "b"
```

### sc.advance() → string

Consome e retorna o caractere atual.

```fig
let sc = flex.scanner("abc")
print(sc.advance())  # "a"
print(sc.advance())  # "b"
```

### sc.advance_n(n) → string

Consome e retorna os próximos `n` caracteres.

```fig
let sc = flex.scanner("abcdef")
print(sc.advance_n(3))  # "abc"
```

---

## Scanner — Matching

### sc.try_match(ch) → bool

Se o caractere atual é `ch`, consome e retorna `true`. Caso contrário, retorna `false`.

```fig
let sc = flex.scanner("abc")
print(sc.try_match("a"))  # true
print(sc.try_match("x"))  # false
```

### sc.match_str(str) → bool

Se os próximos caracteres coincidem com `str`, consome todos e retorna `true`.

```fig
let sc = flex.scanner("hello world")
print(sc.match_str("hello"))  # true
print(sc.pos)                 # 5
```

---

## Scanner — Varredura

### sc.skip_while(fn) → int

Avança enquanto `fn(ch)` retorna `true`. Retorna o número de caracteres pulados.

```fig
let sc = flex.scanner("   abc")
let n = sc.skip_while(flex.is_space)
print(n)  # 3
```

### sc.take_while(fn) → string

Consome caracteres enquanto `fn(ch)` retorna `true` e retorna a string acumulada.

```fig
let sc = flex.scanner("123abc")
print(sc.take_while(flex.is_digit))  # "123"
```

### sc.skip_until(ch) → int

Avança até encontrar o caractere `ch` (sem consumí-lo). Retorna quantos caracteres pulou.

```fig
let sc = flex.scanner("abc;def")
print(sc.skip_until(";"))  # 3
print(sc.peek())           # ";"
```

### sc.take_until(ch) → string

Consome caracteres até encontrar `ch` (sem consumí-lo) e retorna a string acumulada.

```fig
let sc = flex.scanner("abc;def")
print(sc.take_until(";"))  # "abc"
```

---

## Scanner — Posição

### sc.mark() → int

Salva a posição atual e retorna como inteiro.

```fig
let sc = flex.scanner("abc")
let m = sc.mark()
sc.advance()
sc.advance()
print(sc.since(m))  # "ab"
```

### sc.since(mark) → string

Retorna o texto entre a posição `mark` e a posição atual.

```fig
let sc = flex.scanner("hello")
let m = sc.mark()
sc.advance_n(3)
print(sc.since(m))  # "hel"
```

### sc.slice(start, end) → string

Retorna a substring de `start` até `end` (exclusivo), sem mover o cursor.

```fig
let sc = flex.scanner("abcdef")
print(sc.slice(1, 4))  # "bcd"
```

### sc.rest() → string

Retorna o restante do texto a partir da posição atual, sem mover o cursor.

```fig
let sc = flex.scanner("abcdef")
sc.advance_n(3)
print(sc.rest())  # "def"
```

### sc.is_eof() → bool

Retorna `true` se o cursor chegou ao fim do texto.

```fig
let sc = flex.scanner("ab")
sc.advance_n(2)
print(sc.is_eof())  # true
```

### sc.reset() → null

Retorna o cursor para o início (`pos=0`, `line=1`, `col=1`).

```fig
let sc = flex.scanner("abc")
sc.advance_n(3)
sc.reset()
print(sc.pos)  # 0
```

---

## Lexer — Configuração

### lex.rule(type, matcher) → null

Registra uma regra de tokenização. `matcher` pode ser uma string literal, uma lista de strings (keywords com word boundary) ou uma função `fn(scanner) → string|null`.

```fig
let lex = flex.lexer("42 + x")
lex.rule("NUM", fn(sc) {
    if (!flex.is_digit(sc.peek())) { return null }
    return sc.take_while(flex.is_digit)
})
lex.rule("PLUS", "+")
lex.rule("KW", ["let", "if", "fn"])
```

### lex.skip(fn) → null

Registra uma função de skip. Recebe o scanner e retorna `true` se pulou algo.

```fig
lex.skip(fn(sc) {
    if (!flex.is_space(sc.peek())) { return false }
    sc.skip_while(flex.is_space)
    return true
})
```

### lex.on_error(fn) → null

Registra um handler de erro para caracteres que não casam com nenhuma regra.

```fig
lex.on_error(fn(sc) {
    print("erro no caractere:", sc.peek())
    sc.advance()
})
```

---

## Lexer — Consumo

### lex.next() → object|null

Consome e retorna o próximo token, ou `null` se EOF. O token é um objeto `{type, value, line, col, pos}`.

```fig
let tok = lex.next()
print(tok.type, tok.value)  # "NUM" "42"
```

### lex.peek() → object|null

Retorna o próximo token sem consumí-lo.

```fig
let tok = lex.peek()
print(tok.type)  # "NUM"
```

### lex.expect(type) → object

Consome o próximo token e lança erro se o `type` não bate.

```fig
let tok = lex.expect("NUM")
print(tok.value)  # "42"
```

### lex.expect_value(type, value) → object

Consome o próximo token e lança erro se `type` ou `value` não batem.

```fig
let tok = lex.expect_value("KW", "let")
```

### lex.try_match(type) → object|null

Se o próximo token tem o `type` especificado, consome e retorna. Caso contrário, retorna `null`.

```fig
let tok = lex.try_match("PLUS")
if (tok != null) {
    print("encontrou +")
}
```

### lex.match_any(types) → object|null

Se o próximo token tem um dos tipos da lista, consome e retorna. Caso contrário, retorna `null`.

```fig
let tok = lex.match_any(["PLUS", "MINUS"])
```

---

## Lexer — Estado

### lex.is_eof() → bool

Retorna `true` se não há mais tokens.

```fig
print(lex.is_eof())  # false
```

### lex.all() → list

Consome todos os tokens restantes e retorna como lista. Alias: `collect()`.

```fig
let tokens = lex.all()
for tok in tokens {
    print(tok.type, tok.value)
}
```

### lex.collect() → list

Alias para `all()`.

### lex.reset() → null

Reinicia o lexer (scanner volta ao início, limpa buffer de peek).

```fig
lex.reset()
print(lex.peek().type)  # primeiro token novamente
```

---

## Parser — Registro de Parselets

### p.prefix(type, fn) → null

Registra um parselet de prefixo. O callback recebe `(parser, token)`.

```fig
p.prefix("NUM", fn(_p, tok) {
    return {type: "Num", value: int(tok.value)}
})
```

### p.infix(type, precedence, fn) → null

Registra um parselet de infixo. O callback recebe `(parser, left, token)`.

```fig
p.infix("PLUS", 10, fn(p, left, _tok) {
    return {type: "Add", left: left, right: p.expr(10)}
})
```

### p.infix_right(type, precedence, fn) → null

Registra um parselet de infixo associativo à direita. Mesmo formato que `infix`, mas o callback deve usar `prec - 1` para associação à direita.

```fig
p.infix_right("POWER", 30, fn(p, left, _tok) {
    return {type: "Pow", left: left, right: p.expr(29)}
})
```

### p.postfix(type, precedence, fn) → null

Registra um parselet de posfixo. O callback recebe `(parser, left, token)`.

```fig
p.postfix("BANG", 50, fn(_p, left, _tok) {
    return {type: "Factorial", operand: left}
})
```

### p.stmt(type, fn) → null

Registra um parselet de statement por tipo de token. Opcionalmente aceita valor: `stmt(type, value, fn)`.

```fig
p.stmt("KW", "let", fn(p) {
    let name = p.expect("IDENT")
    p.expect("EQ")
    let val = p.expr(0)
    return {type: "Let", name: name.value, value: val}
})
```

---

## Parser — Parsing

### p.expr(min_prec) → any

Analisa uma expressão com precedência mínima `min_prec` (Pratt parsing).

```fig
let ast = p.expr(0)
print(ast)
```

### p.parse() → list

Analisa todas as statements até EOF e retorna como lista.

```fig
let stmts = p.parse()
```

### p.parse_stmt() → any

Analisa uma única statement (tenta stmt handlers registrados, fallback para expressão).

```fig
let stmt = p.parse_stmt()
```

### p.block() → list

Espera `{`, analisa statements até `}`, retorna como lista.

```fig
let body = p.block()
```

---

## Parser — Consumo de Tokens

### p.expect(type) → object

Consome o próximo token e lança erro se o tipo não bate.

```fig
p.expect("RPAREN")
```

### p.expect_value(type, value) → object

Consome o próximo token e lança erro se tipo ou valor não batem.

```fig
p.expect_value("KW", "fn")
```

### p.try_match(type) → object|null

Se o próximo token tem o tipo, consome e retorna. Caso contrário, retorna `null`.

```fig
let tok = p.try_match("SEMICOLON")
```

### p.match_value(type, value) → object|null

Se o próximo token tem tipo e valor correspondentes, consome e retorna.

```fig
let tok = p.match_value("KW", "return")
```

### p.match_any(types) → object|null

Se o próximo token tem um dos tipos da lista, consome e retorna.

```fig
let op = p.match_any(["PLUS", "MINUS"])
```

---

## Parser — Inspeção

### p.peek() → object|null

Retorna o próximo token sem consumí-lo.

```fig
let tok = p.peek()
print(tok.type)
```

### p.peek_is(type) → bool

Retorna `true` se o próximo token é do tipo especificado.

```fig
if (p.peek_is("RPAREN")) {
    p.expect("RPAREN")
}
```

### p.peek_is_value(type, value) → bool

Retorna `true` se o próximo token tem tipo e valor correspondentes.

```fig
if (p.peek_is_value("KW", "else")) {
    p.expect_value("KW", "else")
}
```

### p.is_eof() → bool

Retorna `true` se não há mais tokens.

```fig
while (!p.is_eof()) {
    let stmt = p.parse_stmt()
}
```

---

## Parser — Utilitários

### p.error(msg) → null

Lança um erro de parse com a posição atual do lexer.

```fig
p.error("expressão inválida")
# Erro: [1:5] expressão inválida
```

### p.sep_by(separator_type, fn) → list

Analisa itens separados por um token do tipo `separator_type`. `fn` recebe o parser e retorna o item.

```fig
let args = p.sep_by("COMMA", fn(p) {
    return p.expr(0)
})
```

### p.many(fn) → list

Analisa itens repetidamente até `fn` retornar `null`.

```fig
let items = p.many(fn(p) {
    return p.try_match("ITEM")
})
```

### p.between(open_type, close_type, fn) → any

Espera `open_type`, executa `fn`, espera `close_type`.

```fig
let inner = p.between("LPAREN", "RPAREN", fn(p) {
    return p.expr(0)
})
```

---

## Resumo

| Categoria | Funções |
|-----------|---------|
| Constantes | `VERSION`, `EOF` |
| Fábricas | `scanner`, `lexer`, `parser` |
| Helpers — Caracteres | `is_digit`, `is_alpha`, `is_alnum`, `is_space`, `is_upper`, `is_lower`, `is_hex`, `is_punct`, `is_newline` |
| Helpers — Utilitários | `char_code`, `from_code`, `token` |
| Helpers — Erros | `error`, `error_unexpected`, `error_expected` |
| Scanner — Propriedades | `src`, `len`, `pos`, `line`, `col` |
| Scanner — Leitura | `peek`, `peek_at`, `advance`, `advance_n` |
| Scanner — Matching | `try_match`, `match_str` |
| Scanner — Varredura | `skip_while`, `take_while`, `skip_until`, `take_until` |
| Scanner — Posição | `mark`, `since`, `slice`, `rest`, `is_eof`, `reset` |
| Lexer — Configuração | `rule`, `skip`, `on_error` |
| Lexer — Consumo | `next`, `peek`, `expect`, `expect_value`, `try_match`, `match_any` |
| Lexer — Estado | `is_eof`, `all`, `collect`, `reset` |
| Parser — Registro | `prefix`, `infix`, `infix_right`, `postfix`, `stmt` |
| Parser — Parsing | `expr`, `parse`, `parse_stmt`, `block` |
| Parser — Consumo | `expect`, `expect_value`, `try_match`, `match_value`, `match_any` |
| Parser — Inspeção | `peek`, `peek_is`, `peek_is_value`, `is_eof` |
| Parser — Utilitários | `error`, `sep_by`, `many`, `between` |

**Total: 17 funções de módulo + 5 propriedades de scanner + 16 métodos de scanner + 13 métodos de lexer + 21 métodos de parser**
