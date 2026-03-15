# use json

Módulo para serialização e deserialização de JSON.

```fig
use json
```

---

## Serialização

### json.stringify(value) → string

Converte um valor FigC para uma string JSON. Aceita objetos, arrays, strings, números, booleanos e `null`. Valores não serializáveis (funções, structs, enums) são convertidos para `null`. `NaN` e `Infinity` também são convertidos para `null` (conforme a especificação JSON).

```fig
print(json.stringify(42))           # 42
print(json.stringify("hello"))      # "hello"
print(json.stringify(true))         # true
print(json.stringify([1, 2, 3]))    # [1, 2, 3]
print(json.stringify({name: "FigC", version: 1}))
# {"name":"FigC", "version":1}
```

### json.stringify(value, indent) → string

Com o segundo argumento `indent` (inteiro), produz JSON formatado com indentação.

```fig
let data = {name: "FigC", tags: ["lang", "fast"]}
print(json.stringify(data, 2))
# {
#   "name": "FigC",
#   "tags": [
#     "lang",
#     "fast"
#   ]
# }
```

---

## Deserialização

### json.parse(str) → value

Converte uma string JSON para um valor FigC. Objetos JSON viram `object`, arrays viram `list`, strings viram `string`, números inteiros viram `int`, números com ponto viram `float`, `true`/`false` viram `bool`, e `null` vira `null`.

```fig
let obj = json.parse("{\"name\": \"FigC\", \"version\": 1}")
print(obj.name)     # FigC
print(obj.version)  # 1

let arr = json.parse("[1, 2, 3]")
print(arr)  # [1, 2, 3]

let num = json.parse("42")
print(num)  # 42
```

Suporta todas as escape sequences da especificação JSON: `\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`, e `\uXXXX` (Unicode).

```fig
let text = json.parse("\"line1\\nline2\"")
print(text)
# line1
# line2
```

---

## Roundtrip

É possível fazer parse → stringify → parse sem perda de dados para os tipos suportados:

```fig
let original = "{\"a\": 1, \"b\": [2, 3], \"c\": {\"d\": true}}"
let parsed = json.parse(original)
let back = json.stringify(parsed)
let reparsed = json.parse(back)
print(reparsed.a)    # 1
print(reparsed.c.d)  # true
```

---

## Resumo

| Função                        | Descrição                             |
|-------------------------------|---------------------------------------|
| `json.parse(str)`             | Converte string JSON → valor FigC     |
| `json.stringify(value)`       | Converte valor FigC → string JSON     |
| `json.stringify(value, indent)` | Converte com indentação (pretty print)|
