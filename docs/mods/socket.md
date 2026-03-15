# use socket

Módulo para comunicação via sockets TCP e UDP usando POSIX sockets. Sem dependências externas.

```fig
use socket
```

---

## TCP — Cliente

### socket.tcpConnect(host, port) → sock

Cria uma conexão TCP com o servidor especificado. Retorna um handle de socket.

```fig
let conn = socket.tcpConnect("127.0.0.1", 8080)
socket.send(conn, "GET / HTTP/1.0\r\n\r\n")
let resp = socket.recv(conn)
print(resp)
socket.close(conn)
```

---

## TCP — Servidor

### socket.tcpServer(host, port) → sock

Cria um servidor TCP (bind + listen com SO_REUSEADDR). Retorna um handle do servidor.

```fig
let server = socket.tcpServer("0.0.0.0", 9000)
print("listening on port 9000")
```

### socket.accept(server) → sock

Aceita uma conexão de entrada no servidor. Bloqueia até um cliente conectar. Retorna um handle do cliente conectado.

```fig
let client = socket.accept(server)
let data = socket.recv(client)
socket.send(client, "hello!")
socket.close(client)
```

### socket.listen(sock, backlog?) → bool

Coloca o socket em modo de escuta. `backlog` define o tamanho da fila (padrão: 128). Nota: `tcpServer` já chama `listen` internamente — use esta função apenas quando criar o socket manualmente.

```fig
socket.listen(server, 64)
```

---

## UDP

### socket.udpOpen() → sock

Cria um socket UDP. Retorna um handle de socket.

```fig
let sock = socket.udpOpen()
```

### socket.udpBind(sock, host, port) → bool

Vincula o socket UDP a um endereço local. Necessário para receber datagramas.

```fig
let sock = socket.udpOpen()
socket.udpBind(sock, "0.0.0.0", 5000)
```

### socket.sendTo(sock, data, host, port) → int

Envia dados para um endereço específico via UDP. Retorna o número de bytes enviados.

```fig
let n = socket.sendTo(sock, "hello", "127.0.0.1", 5001)
print("enviado:", n, "bytes")
```

### socket.recvFrom(sock, size?) → object

Recebe dados via UDP. Retorna um objeto com `{data, host, port}` indicando os dados e a origem.

```fig
let msg = socket.recvFrom(sock)
print("dados:", msg.data)
print("de:", msg.host, ":", msg.port)
```

---

## Envio e Recebimento (TCP/UDP)

### socket.send(sock, data) → int

Envia dados pelo socket (TCP). Retorna o número de bytes enviados. Faz envio completo (loop de send).

```fig
let sent = socket.send(conn, "hello world")
print("bytes enviados:", sent)
```

### socket.recv(sock, size?) → string

Recebe dados do socket. `size` define o tamanho máximo do buffer (padrão: 4096, máximo: 1MB). Retorna a string recebida.

```fig
let data = socket.recv(conn)        # até 4096 bytes
let data2 = socket.recv(conn, 8192) # até 8192 bytes
```

---

## Controle de Socket

### socket.close(sock) → null

Fecha o socket.

```fig
socket.close(conn)
```

### socket.setTimeout(sock, ms) → bool

Define timeout de envio e recebimento em milissegundos.

```fig
socket.setTimeout(conn, 5000)  # 5 segundos
```

### socket.setOption(sock, opt, val) → bool

Define uma opção do socket. Opções disponíveis:

| Opção        | Nível       | Descrição                   |
|--------------|-------------|-----------------------------|
| `"reuseaddr"`| SOL_SOCKET  | Reutilizar endereço local   |
| `"keepalive"`| SOL_SOCKET  | Manter conexão ativa        |
| `"broadcast"`| SOL_SOCKET  | Permitir broadcast UDP      |
| `"nodelay"`  | IPPROTO_TCP | Desabilitar Nagle (TCP)     |

```fig
socket.setOption(conn, "nodelay", true)
socket.setOption(conn, "keepalive", true)
```

### socket.isConnected(sock) → bool

Verifica se o socket está conectado (via poll + getpeername).

```fig
if socket.isConnected(conn) {
    print("ainda conectado")
}
```

---

## Informações de Endereço

### socket.getAddress(sock) → object

Retorna o endereço local do socket como `{host, port}`.

```fig
let addr = socket.getAddress(server)
print(addr.host)  # "0.0.0.0"
print(addr.port)  # 9000
```

### socket.getPeerAddress(sock) → object

Retorna o endereço remoto (peer) do socket como `{host, port}`.

```fig
let peer = socket.getPeerAddress(conn)
print(peer.host)  # "192.168.1.100"
print(peer.port)  # 54321
```

---

## Exemplo Completo — Echo Server

```fig
use socket

# Servidor echo simples
let server = socket.tcpServer("127.0.0.1", 9000)
print("echo server em :9000")

let client = socket.accept(server)
let data = socket.recv(client)
print("recebido:", data)

socket.send(client, data)  # echo
socket.close(client)
socket.close(server)
```

---

## Resumo

| Função           | Args  | Retorno | Descrição                      |
|------------------|-------|---------|--------------------------------|
| `tcpConnect`     | 2     | object  | Conecta TCP a host:port        |
| `tcpServer`      | 2     | object  | Cria servidor TCP              |
| `accept`         | 1     | object  | Aceita conexão de entrada      |
| `udpOpen`        | 0     | object  | Cria socket UDP                |
| `udpBind`        | 3     | bool    | Vincula UDP a host:port        |
| `send`           | 2     | int     | Envia dados (TCP)              |
| `recv`           | 1–2   | string  | Recebe dados                   |
| `sendTo`         | 4     | int     | Envia datagrama UDP            |
| `recvFrom`       | 1–2   | object  | Recebe datagrama UDP           |
| `close`          | 1     | null    | Fecha socket                   |
| `setTimeout`     | 2     | bool    | Define timeout (ms)            |
| `setOption`      | 3     | bool    | Define opção do socket         |
| `getAddress`     | 1     | object  | Endereço local                 |
| `getPeerAddress` | 1     | object  | Endereço remoto                |
| `listen`         | 1–2   | bool    | Modo escuta (listen)           |
| `isConnected`    | 1     | bool    | Verifica conexão               |
