# Async — Modelo de Concorrência para FigC

## 1. Visão Geral

FigC é um interpretador tree-walk: a execução percorre a AST diretamente, usando a
call stack do C como pilha de chamadas. Isso significa que não existe bytecode nem
instruction pointer que possamos pausar trivialmente — quando `fig_eval()` está no
meio de uma expressão, todo o estado vive em variáveis locais do C espalhadas por
dezenas de frames de recursão.

A solução é dar a cada task assíncrona **sua própria stack** via `ucontext`
(POSIX), criando **coroutines cooperativas**. Cada `await` faz um
`swapcontext()` de volta ao scheduler, que decide qual task rodar em seguida.

```
┌──────────────────────────────────────────┐
│              Programa FigC               │
│     async fn · await · spawn · select    │
├──────────────────────────────────────────┤
│            Task Scheduler                │
│   ready queue · timer heap · cancel set  │
├──────────────────────────────────────────┤
│             Event Loop                   │
│   epoll (Linux) · kqueue (macOS/BSD)     │
├──────────────────────────────────────────┤
│           Coroutine Engine               │
│   ucontext_t · stack por task            │
├──────────────────────────────────────────┤
│              OS Kernel                   │
└──────────────────────────────────────────┘
```

---

## 2. Sintaxe

### 2.1 Declaração async

```fig
async fn fetchUser(id) {
    let res = await http.get("/users/" + id)
    return res.body
}
```

`async fn` cria uma função que, ao ser chamada, retorna um **Future** em vez de
executar o corpo imediatamente. O corpo só começa a rodar quando o Future é
*awaited* ou *spawned*.

### 2.2 Await

```fig
let user = await fetchUser(42)
```

`await` é um **ponto de suspensão** — o operador:
1. Se o operando já é um valor resolvido (não-Future), retorna ele diretamente.
2. Se é um Future pendente, suspende a task atual e agenda o Future para execução.
3. Quando o Future resolve, a task retoma com o valor resultante.

`await` só pode aparecer dentro de `async fn` ou no **top-level** do script
(o top-level é implicitamente async — o módulo inteiro roda como a task principal).

### 2.3 Spawn

```fig
let task = spawn fetchData()
# continua executando sem esperar

# pode esperar depois se quiser
let result = await task
```

`spawn` agenda uma task para execução **concorrente** sem bloquear. Retorna um
Future que pode ser awaited mais tarde. A task começa a rodar na próxima iteração
do event loop (ou imediatamente se o scheduler decidir).

Também aceita blocos anônimos:

```fig
spawn {
    let data = await http.get("/heavy-endpoint")
    print(data.body)
}
```

### 2.4 Sleep

```fig
await sleep(100)   # pausa 100ms
```

`sleep` retorna um Future que resolve após N milissegundos. Internamente, registra
um timer no event loop.

### 2.5 Select

```fig
select {
    user = await fetchUser(1)
    post = await fetchPost(1)
}
```

`select` recebe N branches, cada um com um `await`. **O primeiro a resolver
vence** — os demais são cancelados. É o equivalente a `Promise.race()` em JS.

Útil para timeouts:

```fig
select {
    data = await http.get("/slow-api")
    _    = await sleep(5000)
}

if (data == null) {
    print("timeout!")
}
```

### 2.6 Cancelamento

```fig
let task = spawn fetchData()

# ... mais tarde ...
task.cancel()

print(task.cancelled)  # true
```

`cancel()` seta um flag no Future. Na próxima vez que a task faz um `await`
interno, ela checa o flag e aborta. Cancelamento é **cooperativo**, não
interrompe código no meio — a task precisa chegar a um ponto de suspensão.

---

## 3. Modelo de Execução

### 3.1 Fluxo de uma chamada async

```
1. Parser vê `async fn fetch()` → cria NODE_ASYNC_FN
2. VM encontra NODE_ASYNC_FN → cria FigFunction com flag is_async=1
3. Chamada `fetch()` → NÃO executa o corpo
   → cria FigFuture(state=PENDING, coro=NULL)
   → armazena args + closure no Future
   → retorna o Future como FigValue
4. `await future` →
   a. Se future.state == RESOLVED → retorna future.value
   b. Se future.state == PENDING →
      - Cria coroutine (ucontext + stack)
      - Muda state para RUNNING
      - Adiciona à ready queue
      - swapcontext() para o scheduler
   c. Se future.state == RUNNING →
      - Registra a task atual como "waiting on" este future
      - swapcontext() para o scheduler
5. Corpo da async fn executa na coroutine
   - Se encontra `await` interno → suspende (swapcontext → scheduler)
   - Se faz `return` → future.state = RESOLVED, future.value = resultado
   - Se dá erro → future.state = REJECTED, future.error = mensagem
6. Scheduler acorda quem estava esperando o future
```

### 3.2 Loop principal

```
fig_event_loop_run(loop):
    while tem_tasks_ativas:

        1. READY QUEUE
           - Tira task da fila
           - swapcontext(scheduler → task)
           - Task roda até o próximo await/return/erro
           - swapcontext(task → scheduler)

        2. TIMERS
           - Verifica heap de timers
           - Move tasks expiradas para ready queue

        3. I/O POLL
           - epoll_wait(timeout = próximo timer ou 0 se tem ready)
           - Para cada fd pronto, move a task correspondente para ready queue

        4. CANCELAMENTO
           - Tasks canceladas são removidas e seus recursos liberados
```

### 3.3 Regras de scheduling

- **Cooperativo**: tasks nunca são preemptadas, só suspendem em `await`.
- **FIFO**: tasks prontas rodam na ordem em que ficaram prontas.
- **Starvation-free**: tasks de I/O voltam para o final da ready queue.
- **Top-level é uma task**: o script principal é a task #0 e participa do scheduling.

---

## 4. Arquitetura Interna

### 4.1 Novo tipo de valor: `VAL_FUTURE`

```c
typedef enum {
    FUTURE_PENDING,
    FUTURE_RUNNING,
    FUTURE_RESOLVED,
    FUTURE_REJECTED,
    FUTURE_CANCELLED
} FigFutureState;

typedef struct FigFuture {
    int           id;
    FigFutureState state;
    FigValue      value;       /* resultado ou erro */
    FigFunction  *fn;          /* async fn a executar */
    FigValue     *args;        /* argumentos capturados */
    int           argc;
    FigCoroutine *coro;        /* coroutine associada */
    FigState     *task_state;  /* estado (vars/scopes) da task */
    int           cancelled;   /* flag de cancelamento */
    struct FigFuture **waiters;  /* tasks esperando este future */
    int           waiter_count;
} FigFuture;
```

Adicionado ao enum `FigValueType`:

```c
VAL_FUTURE  /* Future/Task handle */
```

### 4.2 Coroutine Engine (`fcorolib.c`)

```c
#include <ucontext.h>

#define CORO_STACK_SIZE (64 * 1024)  /* 64 KB por coroutine */

typedef enum {
    CORO_READY,
    CORO_RUNNING,
    CORO_SUSPENDED,
    CORO_DEAD
} FigCoroState;

typedef struct FigCoroutine {
    ucontext_t    ctx;
    ucontext_t   *scheduler_ctx;  /* para voltar ao scheduler */
    char         *stack;           /* stack alocada */
    FigCoroState  state;
    FigFuture    *future;          /* future dono */
} FigCoroutine;
```

Funções:

```c
/* cria coroutine com stack própria */
FigCoroutine *fig_coro_create(void (*entry)(void *), void *arg);

/* scheduler → coroutine */
void fig_coro_resume(FigCoroutine *coro);

/* coroutine → scheduler (chamada de dentro da task) */
void fig_coro_yield(FigCoroutine *coro);

/* libera stack e contexto */
void fig_coro_destroy(FigCoroutine *coro);
```

**Funcionamento**:

```c
void fig_coro_resume(FigCoroutine *coro) {
    coro->state = CORO_RUNNING;
    swapcontext(coro->scheduler_ctx, &coro->ctx);
    /* volta aqui quando a coroutine faz yield */
}

void fig_coro_yield(FigCoroutine *coro) {
    coro->state = CORO_SUSPENDED;
    swapcontext(&coro->ctx, coro->scheduler_ctx);
    /* volta aqui quando o scheduler faz resume */
}
```

### 4.3 Event Loop (`fdo.c`)

```c
typedef struct FigTimer {
    int64_t      deadline_ms;  /* timestamp absoluto */
    FigFuture   *future;
} FigTimer;

typedef struct FigIOWatcher {
    int          fd;
    FigFuture   *future;
    int          events;  /* EPOLLIN, EPOLLOUT */
} FigIOWatcher;

typedef struct FigEventLoop {
    /* epoll */
    int           epoll_fd;
    FigIOWatcher *watchers;
    int           watcher_count;
    int           watcher_cap;

    /* timers (min-heap por deadline) */
    FigTimer     *timers;
    int           timer_count;
    int           timer_cap;

    /* ready queue (FIFO ring buffer) */
    FigFuture   **ready;
    int           ready_head;
    int           ready_tail;
    int           ready_cap;

    /* controle */
    int           running;
    int           task_count;     /* tasks ativas total */
    int64_t       now_ms;         /* cache de timestamp */
} FigEventLoop;
```

Funções:

```c
FigEventLoop *fig_loop_create(void);
void fig_loop_destroy(FigEventLoop *loop);

/* loop principal — roda até todas as tasks acabarem */
void fig_loop_run(FigEventLoop *loop);

/* registrar interesse em I/O ou timer */
void fig_loop_watch_fd(FigEventLoop *loop, int fd, int events, FigFuture *f);
void fig_loop_unwatch_fd(FigEventLoop *loop, int fd);
void fig_loop_add_timer(FigEventLoop *loop, int64_t ms, FigFuture *f);

/* mover task para ready queue */
void fig_loop_enqueue(FigEventLoop *loop, FigFuture *f);
```

### 4.4 Scheduler (dentro de `fig_loop_run`)

```c
void fig_loop_run(FigEventLoop *loop) {
    while (loop->task_count > 0) {
        loop->now_ms = fig_time_ms();

        /* 1. processar timers expirados */
        while (loop->timer_count > 0 &&
               loop->timers[0].deadline_ms <= loop->now_ms) {
            FigFuture *f = fig_timer_heap_pop(loop);
            f->state = FUTURE_RESOLVED;
            f->value = fig_null();
            fig_future_wake_waiters(loop, f);
        }

        /* 2. rodar ready queue */
        while (fig_loop_has_ready(loop)) {
            FigFuture *f = fig_loop_dequeue(loop);
            if (f->cancelled) {
                fig_future_finalize(f);
                loop->task_count--;
                continue;
            }
            fig_coro_resume(f->coro);
            /* task voltou — checar se terminou */
            if (f->coro->state == CORO_DEAD) {
                fig_future_wake_waiters(loop, f);
                loop->task_count--;
            }
        }

        /* 3. poll I/O */
        int timeout = fig_loop_next_deadline(loop);
        int n = epoll_wait(loop->epoll_fd, events, MAX_EVENTS, timeout);
        for (int i = 0; i < n; i++) {
            FigIOWatcher *w = events[i].data.ptr;
            w->future->state = FUTURE_RESOLVED;
            fig_loop_enqueue(loop, w->future);
        }
    }
}
```

### 4.5 Integração com a VM (`fvm.c`)

A VM precisa de acesso ao event loop corrente (via `FigState` ou global):

```c
/* Adições em FigState */
struct FigState {
    /* ... campos existentes ... */
    FigEventLoop *loop;           /* event loop ativo */
    FigCoroutine *current_coro;   /* coroutine em execução */
};
```

Novos handlers no `fig_exec_statement()` e `fig_eval()`:

```c
/* Em fig_eval(), novo case */
case NODE_AWAIT: {
    FigValue operand = fig_eval(state, node->children[0]);
    if (operand.type != VAL_FUTURE) {
        return operand;  /* valor regular, retorna direto */
    }
    FigFuture *f = operand.as.future;
    if (f->state == FUTURE_RESOLVED) {
        return f->value;
    }
    if (f->state == FUTURE_REJECTED) {
        fig_runtime_error(state, node->line, "%s", f->value.as.string);
        return fig_null();
    }
    /* future pendente: iniciar se necessário */
    if (f->state == FUTURE_PENDING) {
        fig_future_start(state->loop, f, state);
    }
    /* registrar como waiter e suspender */
    fig_future_add_waiter(f, state->current_coro->future);
    fig_coro_yield(state->current_coro);
    /* --- acordou --- */
    if (f->state == FUTURE_RESOLVED) return f->value;
    if (f->state == FUTURE_REJECTED) {
        fig_runtime_error(state, node->line, "%s", f->value.as.string);
        return fig_null();
    }
    return fig_null();  /* cancelled */
}

case NODE_SPAWN: {
    FigValue operand = fig_eval(state, node->children[0]);
    if (operand.type != VAL_FUTURE) {
        /* spawn de algo que não é async — executa e wrapa o resultado */
        FigFuture *f = fig_future_resolved(operand);
        return fig_value_future(f);
    }
    FigFuture *f = operand.as.future;
    fig_future_start(state->loop, f, state);
    return fig_value_future(f);  /* retorna sem suspender */
}
```

### 4.6 Novos tokens e nós no parser

**Lexer** — novos tokens:

```c
TK_ASYNC,   /* async    */
TK_AWAIT,   /* await    */
TK_SPAWN,   /* spawn    */
TK_SELECT,  /* select   */
TK_SLEEP,   /* sleep    (pode ser builtin em vez de keyword) */
```

**Parser** — novos node types:

```c
NODE_ASYNC_FN,   /* async fn decl — mesma estrutura de NODE_FN_DECL + flag */
NODE_AWAIT,      /* await expr    — 1 child (a expressão) */
NODE_SPAWN,      /* spawn expr    — 1 child */
NODE_SELECT,     /* select { }    — N children, cada um é NODE_AWAIT */
```

---

## 5. I/O Assíncrono

### 5.1 HTTP (`fmodlib_http.c`)

O módulo HTTP hoje usa sockets bloqueantes. Para async:

```c
/* Versão async interna de http.get */
static FigValue re_http_get_async(FigValue *args, int argc,
                                   FigState *state, void *udata) {
    /* 1. criar socket non-blocking */
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);

    /* 2. conectar (non-blocking, retorna EINPROGRESS) */
    connect(fd, addr, len);

    /* 3. registrar no epoll e suspender */
    FigFuture *connect_future = fig_future_create();
    fig_loop_watch_fd(state->loop, fd, EPOLLOUT, connect_future);
    fig_coro_yield(state->current_coro);
    /* --- conectado --- */

    /* 4. enviar request (non-blocking) */
    send(fd, request, len, MSG_DONTWAIT);

    /* 5. registrar para leitura e suspender */
    FigFuture *read_future = fig_future_create();
    fig_loop_watch_fd(state->loop, fd, EPOLLIN, read_future);
    fig_coro_yield(state->current_coro);
    /* --- dados chegaram --- */

    /* 6. ler resposta, parsear, retornar */
    recv(fd, buf, size, 0);
    close(fd);
    return parse_response(buf);
}
```

A API do usuário **não muda** — `http.get()` dentro de `async fn` automaticamente
usa a versão non-blocking porque tem acesso ao event loop via `state->loop`.

Se `state->loop == NULL` (código síncrono), usa a versão bloqueante atual.

### 5.2 File I/O (`fmodlib_io.c`)

Para file I/O, a situação é diferente — arquivos em disco local não se beneficiam
muito de non-blocking I/O (o kernel já faz buffering). A abordagem prática:

- **Arquivos pequenos**: mantém blocking (leitura é quase instantânea).
- **Arquivos grandes**: offload para thread pool (ver seção 7).
- **Network filesystems**: se `state->loop` existe, usa threadpool.

```fig
# Funciona naturalmente:
async fn processFiles(paths) {
    let tasks = []
    for path in paths {
        tasks.push(spawn readAndProcess(path))
    }
    # aguardar todos
    for task in tasks {
        await task
    }
}
```

### 5.3 Sleep / Timers

```c
static FigValue re_sleep(FigValue *args, int argc,
                          FigState *state, void *udata) {
    int64_t ms = args[0].as.integer;
    FigFuture *f = fig_future_create();
    fig_loop_add_timer(state->loop, ms, f);
    fig_coro_yield(state->current_coro);
    return fig_null();
}
```

---

## 6. Select

### 6.1 Semântica

`select` lança N operações concorrentes e retorna assim que **uma** resolve.
As demais são canceladas.

```fig
select {
    user = await fetchUser(1)
    timeout = await sleep(3000)
}
```

### 6.2 Implementação

```c
case NODE_SELECT: {
    int n = node->child_count;
    FigFuture **futures = fig_alloc(n * sizeof(FigFuture *));

    /* Iniciar todas as tasks */
    for (int i = 0; i < n; i++) {
        FigNode *branch = node->children[i];
        FigValue val = fig_eval(state, branch->children[1]);  /* a expr */
        futures[i] = val.as.future;
        fig_future_start(state->loop, futures[i], state);
    }

    /* Suspender até uma resolver */
    for (int i = 0; i < n; i++) {
        fig_future_add_waiter(futures[i],
                              state->current_coro->future);
    }
    fig_coro_yield(state->current_coro);
    /* --- acordou porque algum future resolveu --- */

    /* Descobrir qual venceu e cancelar os outros */
    int winner = -1;
    for (int i = 0; i < n; i++) {
        if (futures[i]->state == FUTURE_RESOLVED) {
            if (winner == -1) winner = i;
        }
    }
    for (int i = 0; i < n; i++) {
        if (i != winner && futures[i]->state != FUTURE_RESOLVED) {
            futures[i]->cancelled = 1;
        }
    }

    /* Atribuir resultado à variável do branch vencedor */
    FigNode *winning_branch = node->children[winner];
    const char *var_name = winning_branch->children[0]->value.as.string;
    fig_state_set(state, var_name, futures[winner]->value);

    /* As variáveis dos outros branches ficam null */
    for (int i = 0; i < n; i++) {
        if (i != winner) {
            const char *name = node->children[i]->children[0]->value.as.string;
            fig_state_set(state, name, fig_null());
        }
    }

    fig_free(futures);
    return fig_null();
}
```

---

## 7. Paralelismo com Worker Threads

### 7.1 Motivação

Coroutines + event loop dão **concorrência** (multiplexar I/O), mas não
**paralelismo** (usar múltiplos cores). Para CPU-bound work, precisamos de
threads reais.

### 7.2 Arquitetura

```
                ┌──────────────┐
                │  Main Thread │
                │  Event Loop  │
                │  Scheduler   │
                └──────┬───────┘
                       │ dispatch
          ┌────────────┼────────────┐
          ▼            ▼            ▼
   ┌────────────┐ ┌────────────┐ ┌────────────┐
   │  Worker 0  │ │  Worker 1  │ │  Worker N  │
   │  local Q   │ │  local Q   │ │  local Q   │
   └────────────┘ └────────────┘ └────────────┘
          ▲            ▲            ▲
          └────────────┴────────────┘
                  work stealing
```

### 7.3 Estrutura

```c
#define FIG_WORKER_COUNT  4  /* ou detectar com sysconf */

typedef struct FigWorker {
    pthread_t       thread;
    FigFuture     **queue;      /* deque local */
    int             queue_len;
    int             queue_cap;
    pthread_mutex_t lock;
    int             active;
} FigWorker;

typedef struct FigThreadPool {
    FigWorker       workers[FIG_WORKER_COUNT];
    FigFuture     **global_queue;   /* overflow queue */
    int             global_len;
    int             global_cap;
    pthread_mutex_t global_lock;
    pthread_cond_t  work_available;
    int             shutdown;
} FigThreadPool;
```

### 7.4 Work Stealing

Quando um worker fica sem trabalho:

```
1. Tentar pegar da global queue
2. Se vazia, tentar roubar do deque de outro worker (do tail)
3. Se todos vazios, dormir em condvar até novo trabalho
```

### 7.5 Isolamento de Estado

**Problema**: `FigState` não é thread-safe (variáveis compartilhadas,
sem locks).

**Solução**: cada task em worker thread recebe **clone do FigState**.
Comunicação via Futures (que são acessados com locks internos).

```c
FigState *fig_state_clone(FigState *parent);
/* copia vars, scopes — mas compartilha módulos (read-only) */
```

### 7.6 Sintaxe para paralelismo

```fig
# Spawn padrão — concorrente no mesmo thread (event loop)
let t = spawn fetchData()

# Spawn paralelo — roda em worker thread
let t = spawn.thread fn() {
    # CPU-intensive work aqui
    let result = heavyComputation()
    return result
}

let result = await t
```

---

## 8. Cancelamento

### 8.1 Mecanismo

```c
void fig_future_cancel(FigFuture *f) {
    f->cancelled = 1;
    f->state = FUTURE_CANCELLED;
    /* acordar waiters para que saibam do cancelamento */
    for (int i = 0; i < f->waiter_count; i++) {
        fig_loop_enqueue(loop, f->waiters[i]);
    }
}
```

### 8.2 Propagação

Cancelamento é **cooperativo**: a task cancelada continua rodando até o próximo
`await`, onde detecta o flag e faz cleanup:

```c
/* Dentro de fig_coro_yield, antes de suspender */
if (coro->future->cancelled) {
    coro->state = CORO_DEAD;
    coro->future->state = FUTURE_CANCELLED;
    swapcontext(&coro->ctx, coro->scheduler_ctx);
    /* nunca retorna */
}
```

### 8.3 API do usuário

```fig
let task = spawn longOperation()

# cancelar
task.cancel()

# checar
if (task.cancelled) {
    print("foi cancelado")
}

# await de cancelado retorna null
let result = await task  # null
```

---

## 9. Tratamento de Erros

### 9.1 Rejeição de Future

Se uma `async fn` dá erro, o Future entra em estado REJECTED:

```c
/* No wrapper da coroutine, após executar o corpo */
void async_fn_entry(void *arg) {
    FigFuture *f = arg;
    int status = fig_execute(f->task_state, f->fn->body);
    if (f->task_state->had_error) {
        f->state = FUTURE_REJECTED;
        f->value = fig_string("runtime error ...");
    } else {
        f->state = FUTURE_RESOLVED;
        f->value = f->task_state->return_value;
    }
    f->coro->state = CORO_DEAD;
    swapcontext(&f->coro->ctx, f->coro->scheduler_ctx);
}
```

### 9.2 Propagação no await

Quando `await` recebe um Future rejeitado, propaga o erro:

```fig
async fn willFail() {
    let x = 1 / 0  # runtime error
}

let task = spawn willFail()
let result = await task  # propaga o erro para a task que fez await
```

---

## 10. Interop Sync/Async

### 10.1 Regra

Código sync pode chamar `async fn` — nesse caso, o runtime cria um event loop
temporário e roda de forma blocking até o future resolver:

```fig
# top-level de script sem async
fn main() {
    let data = await fetchUser(1)  # cria mini event loop, bloqueia
    print(data)
}
```

Mas funções sync **dentro** de async fn rodam normalmente (sem suspensão).

### 10.2 Detecção automática

```c
FigValue eval_await(FigState *state, FigNode *node) {
    FigValue val = fig_eval(state, node->children[0]);
    if (val.type != VAL_FUTURE) return val;

    if (state->current_coro) {
        /* dentro de coroutine — suspender cooperativamente */
        return async_await(state, val.as.future);
    } else {
        /* fora de coroutine — blocking await */
        return blocking_await(state, val.as.future);
    }
}

FigValue blocking_await(FigState *state, FigFuture *f) {
    FigEventLoop *tmp = fig_loop_create();
    state->loop = tmp;
    fig_future_start(tmp, f, state);
    fig_loop_run(tmp);  /* bloqueia até o future resolver */
    state->loop = NULL;
    fig_loop_destroy(tmp);
    return f->value;
}
```

---

## 11. Ciclo de Vida de Memória

### 11.1 Ownership

```
FigFuture (heap)
├── args[]         (cópia deep dos argumentos)
├── FigCoroutine   (heap)
│   └── stack      (64KB alocada via fig_alloc)
├── task_state     (clone do FigState da task)
├── waiters[]      (array de ponteiros, não owns)
└── value          (resultado, owned após resolução)
```

### 11.2 Liberação

```
Future resolve/cancel → acorda waiters → coroutine marcada DEAD
                                        ↓
Scheduler detecta CORO_DEAD → fig_coro_destroy() → libera stack
                             → fig_future_finalize() se ninguém mais
                               referencia o future
```

### 11.3 Future ref counting

Futures usam ref counting simples:

```c
typedef struct FigFuture {
    /* ... */
    int ref_count;
} FigFuture;

#define fig_future_ref(f)   ((f)->ref_count++)
#define fig_future_unref(f) do { \
    if (--(f)->ref_count == 0) fig_future_destroy(f); \
} while(0)
```

Quem incrementa ref: quem guarda referência (variável, lista, waiter list).
Quem decrementa: quando a variável sai do escopo, quando removido da waiter list.

---

## 12. Backend de I/O por Plataforma

| Plataforma    | Backend      | Header         |
|---------------|-------------|----------------|
| Linux         | `epoll`     | `<sys/epoll.h>` |
| macOS / BSD   | `kqueue`    | `<sys/event.h>` |
| Windows       | `IOCP`      | `<windows.h>`   |
| Fallback      | `poll`      | `<poll.h>`       |

Abstração via `fig_poll_backend`:

```c
typedef struct FigPollBackend {
    int  (*init)(void);
    void (*destroy)(int handle);
    void (*add_fd)(int handle, int fd, int events, void *data);
    void (*remove_fd)(int handle, int fd);
    int  (*wait)(int handle, FigPollEvent *events, int max, int timeout_ms);
} FigPollBackend;

/* Seleção em compile-time */
#if defined(__linux__)
    extern const FigPollBackend fig_backend_epoll;
    #define FIG_POLL_BACKEND fig_backend_epoll
#elif defined(__APPLE__) || defined(__FreeBSD__)
    extern const FigPollBackend fig_backend_kqueue;
    #define FIG_POLL_BACKEND fig_backend_kqueue
#else
    extern const FigPollBackend fig_backend_poll;
    #define FIG_POLL_BACKEND fig_backend_poll
#endif
```

---

## 13. Resumo de Alterações por Arquivo

| Arquivo           | Alteração                                                    |
|-------------------|--------------------------------------------------------------|
| `flex.c / .h`     | 4 novos tokens: `async`, `await`, `spawn`, `select`         |
| `fparser.c / .h`  | 4 novos node types e parsing rules                           |
| `fvm.c / .h`      | Handlers para `NODE_AWAIT`, `NODE_SPAWN`, `NODE_SELECT`     |
| `fobject.c / .h`  | Novo tipo `VAL_FUTURE`, `FigFuture` struct                  |
| `fcorolib.c`      | Engine de coroutines via `ucontext`                          |
| `fdo.c / .h`      | Event loop, scheduler, timer heap, I/O poll                  |
| `fstate.c / .h`   | Campos `loop`, `current_coro`; `fig_state_clone()`          |
| `fmodlib_http.c`  | Versão non-blocking dos requests (quando loop existe)        |
| `fmem.c / .h`     | `fig_future_alloc/free` (se separar do pool geral)          |
| `ferror.c / .h`   | Propagação de erro por future rejection                      |
| `figconf.h`       | Constantes: `CORO_STACK_SIZE`, `FIG_WORKER_COUNT`           |

---

## 14. Ordem de Implementação

A implementação segue uma ordem incremental onde cada fase resulta em algo
funcional e testável:

### Fase 1 — Coroutines
- Implementar `FigCoroutine` em `fcorolib.c` com `ucontext`
- Testar criação, resume, yield em isolamento (sem async syntax)

### Fase 2 — Future + Event Loop básico
- `FigFuture` em `fobject.c/h`
- Event loop mínimo em `fdo.c` (ready queue + timers, sem epoll)
- `sleep()` como primeira função async

### Fase 3 — Syntax (async/await/spawn)
- Tokens em `flex.c`
- Parsing em `fparser.c`
- Handlers na VM em `fvm.c`
- Scripts simples com `async fn` + `await` + `spawn`

### Fase 4 — I/O Poll
- Backend epoll em `fdo.c`
- HTTP non-blocking em `fmodlib_http.c`
- Testar requests HTTP concorrentes

### Fase 5 — Select + Cancel
- `select` no parser e VM
- Cancelamento cooperativo
- Timeout patterns

### Fase 6 — Workers (paralelismo)
- Thread pool em `fdo.c`
- Work stealing
- `spawn.thread`
- State cloning
