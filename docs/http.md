# use http — Biblioteca HTTP

Módulo builtin para requisições HTTP e manipulação de URLs/JSON em FigC.

```fig
use http
```

> Suporta HTTP/1.1 via sockets POSIX. Sem dependências externas.

---

## Requisições

Todas as funções de requisição retornam um objeto resposta:
```fig
{
    status: 200,
    statusText: "OK",
    headers: {content-type: "text/html", ...},
    body: "..."
}
```

Em caso de erro de conexão, retornam:
```fig
{status: 0, statusText: "connection error", headers: {}, body: ""}
```

### http.get(url, headers?) → object
Faz uma requisição GET.
```fig
let res = http.get("http://example.com/api/users")
print(res.status)            # 200
print(res.body)              # "..."

# com headers customizados
let res = http.get("http://api.com/data", {
    Authorization: "Bearer token123"
})
```

### http.post(url, body, headers?) → object
Faz uma requisição POST. O body é enviado como string.
```fig
let res = http.post("http://api.com/users", http.jsonEncode({
    name: "Carlos",
    age: 30
}), {
    Content-Type: "application/json"
})
print(res.status)            # 201
```

### http.put(url, body, headers?) → object
Faz uma requisição PUT.
```fig
let res = http.put("http://api.com/users/1", http.jsonEncode({
    name: "Carlos Updated"
}), {
    Content-Type: "application/json"
})
```

### http.patch(url, body, headers?) → object
Faz uma requisição PATCH.
```fig
let res = http.patch("http://api.com/users/1", http.jsonEncode({
    age: 31
}), {
    Content-Type: "application/json"
})
```

### http.delete(url, headers?) → object
Faz uma requisição DELETE.
```fig
let res = http.delete("http://api.com/users/1")
print(res.status)            # 204
```

### http.head(url, headers?) → object
Faz uma requisição HEAD (retorna apenas headers, body vazio).
```fig
let res = http.head("http://example.com")
print(res.status)            # 200
print(res.headers)           # {content-type: "text/html", ...}
print(res.body)              # ""
```

---

## Configuração

### http.setTimeout(ms) → null
Define o timeout das requisições em milissegundos. Padrão: 30000 (30s).
```fig
http.setTimeout(5000)        # 5 segundos
```

### http.setBaseURL(url) → null
Define uma URL base que será prefixada em todas as requisições que não começam com `http://`.
```fig
http.setBaseURL("http://api.com/v1")
let res = http.get("/users")  # requisita http://api.com/v1/users
```

### http.setHeader(key, value) → null
Define um header padrão que será enviado em todas as requisições.
```fig
http.setHeader("Authorization", "Bearer token123")
http.setHeader("Accept", "application/json")
let res = http.get("http://api.com/data")  # envia os headers acima
```

### http.clearHeaders() → null
Remove todos os headers padrão definidos com `setHeader`.
```fig
http.clearHeaders()
```

---

## URL

### http.urlEncode(string) → string
Codifica uma string para uso seguro em URLs (percent-encoding).
```fig
http.urlEncode("hello world")       # "hello%20world"
http.urlEncode("a=1&b=2")          # "a%3D1%26b%3D2"
```

### http.urlDecode(string) → string
Decodifica uma string percent-encoded.
```fig
http.urlDecode("hello%20world")     # "hello world"
http.urlDecode("a%3D1%26b%3D2")    # "a=1&b=2"
```

### http.buildURL(base, params) → string
Constrói uma URL com query string a partir de um objeto de parâmetros.
```fig
http.buildURL("http://api.com/search", {
    q: "figc lang",
    page: 1,
    limit: 10
})
# "http://api.com/search?q=figc%20lang&page=1&limit=10"
```

### http.parseURL(url) → object
Decompõe uma URL em suas partes.
```fig
let parts = http.parseURL("http://api.com:8080/users?page=1&limit=10")
# {
#     scheme: "http",
#     host: "api.com",
#     port: 8080,
#     path: "/users",
#     query: "page=1&limit=10"
# }
```

### http.parseQuery(queryString) → object
Transforma uma query string em um objeto.
```fig
http.parseQuery("page=1&limit=10&q=hello+world")
# {page: "1", limit: "10", q: "hello world"}
```

---

## JSON

### http.jsonEncode(value) → string
Serializa um valor FigC para uma string JSON.
```fig
http.jsonEncode({name: "Fig", version: 1})
# "{\"name\":\"Fig\",\"version\":1}"

http.jsonEncode([1, 2, 3])
# "[1,2,3]"

http.jsonEncode("hello")
# "\"hello\""
```

### http.jsonDecode(string) → value
Parseia uma string JSON para um valor FigC.
```fig
let data = http.jsonDecode("{\"name\":\"Fig\",\"version\":1}")
print(data.name)             # "Fig"
print(data.version)          # 1

let list = http.jsonDecode("[1, 2, 3]")
print(list[0])               # 1
```

---

## Resumo

| Função          | Retorno  | Descrição                              |
|-----------------|----------|----------------------------------------|
| `get`           | object   | Requisição GET                         |
| `post`          | object   | Requisição POST                        |
| `put`           | object   | Requisição PUT                         |
| `patch`         | object   | Requisição PATCH                       |
| `delete`        | object   | Requisição DELETE                      |
| `head`          | object   | Requisição HEAD                        |
| `setTimeout`    | null     | Define timeout em ms                   |
| `setBaseURL`    | null     | Define URL base                        |
| `setHeader`     | null     | Define header padrão                   |
| `clearHeaders`  | null     | Remove headers padrão                  |
| `urlEncode`     | string   | Percent-encoding                       |
| `urlDecode`     | string   | Decodifica percent-encoding            |
| `buildURL`      | string   | Constroi URL com query params          |
| `parseURL`      | object   | Decompõe URL em partes                 |
| `parseQuery`    | object   | Parseia query string                   |
| `jsonEncode`    | string   | Valor → JSON string                    |
| `jsonDecode`    | value    | JSON string → valor                    |

**Total: 17 funções** em 4 categorias.
