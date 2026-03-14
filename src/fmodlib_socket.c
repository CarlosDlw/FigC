/*
** fmodlib_socket.c — Socket builtin module for FigC
**
** Provides: tcpConnect, tcpServer, accept, udpOpen, udpBind,
**           send, recv, sendTo, recvFrom, close,
**           setTimeout, setOption, getAddress, getPeerAddress,
**           listen, isConnected.
**
** Pure C — POSIX sockets, no external dependencies.
*/

#include "fmodlib_socket.h"
#include "fmem.h"
#include "ferror.h"

#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/time.h>
#include <fcntl.h>
#include <poll.h>

/* ================================================================
** Internal helpers
** ================================================================ */

#define SOCK_KEY  "__socket_fd"

/* Wrap a socket fd into a FigObject */
static FigValue wrap_sock(int fd) {
    FigObject *obj = fig_object_new();
    fig_object_set(obj, SOCK_KEY, fig_int((fig_Integer)fd));
    return fig_object(obj);
}

/* Extract socket fd from a FigValue (expects VAL_OBJECT) */
static int unwrap_sock(FigValue v) {
    if (v.type != VAL_OBJECT) return -1;
    FigValue *p = fig_object_get(v.as.object, SOCK_KEY);
    if (!p || p->type != VAL_INT) return -1;
    return (int)p->as.integer;
}

/* Resolve host string to sockaddr_in.
** Returns 0 on success, -1 on failure. */
static int resolve_host(const char *host, int port, struct sockaddr_in *addr) {
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons((uint16_t)port);

    /* Try numeric first */
    if (inet_pton(AF_INET, host, &addr->sin_addr) == 1) {
        return 0;
    }

    /* DNS lookup */
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, NULL, &hints, &res) != 0) {
        return -1;
    }
    struct sockaddr_in *raddr = (struct sockaddr_in *)res->ai_addr;
    addr->sin_addr = raddr->sin_addr;
    freeaddrinfo(res);
    return 0;
}

/* Build an address info object {host: "...", port: N} */
static FigValue make_addr_obj(struct sockaddr_in *addr) {
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr->sin_addr, ip, sizeof(ip));

    FigObject *obj = fig_object_new();
    fig_object_set(obj, "host", fig_string(ip));
    fig_object_set(obj, "port", fig_int((fig_Integer)ntohs(addr->sin_port)));
    return fig_object(obj);
}

/* ================================================================
** socket.tcpConnect(host, port) → sock
** ================================================================ */

static FigValue sock_tcpConnect(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "socket.tcpConnect(host, port): expected string, int");
        return fig_null();
    }

    const char *host = args[0].as.string;
    int port = (int)args[1].as.integer;

    struct sockaddr_in addr;
    if (resolve_host(host, port, &addr) < 0) {
        fig_runtime_error(state, 0,
            "socket.tcpConnect: cannot resolve host '%s'", host);
        return fig_null();
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.tcpConnect: socket creation failed: %s", strerror(errno));
        return fig_null();
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        fig_runtime_error(state, 0,
            "socket.tcpConnect: connection to %s:%d failed: %s",
            host, port, strerror(errno));
        return fig_null();
    }

    return wrap_sock(fd);
}

/* ================================================================
** socket.tcpServer(host, port) → server sock
** ================================================================ */

static FigValue sock_tcpServer(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "socket.tcpServer(host, port): expected string, int");
        return fig_null();
    }

    const char *host = args[0].as.string;
    int port = (int)args[1].as.integer;

    struct sockaddr_in addr;
    if (resolve_host(host, port, &addr) < 0) {
        fig_runtime_error(state, 0,
            "socket.tcpServer: cannot resolve host '%s'", host);
        return fig_null();
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.tcpServer: socket creation failed: %s", strerror(errno));
        return fig_null();
    }

    /* Allow address reuse */
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        fig_runtime_error(state, 0,
            "socket.tcpServer: bind to %s:%d failed: %s",
            host, port, strerror(errno));
        return fig_null();
    }

    if (listen(fd, 128) < 0) {
        close(fd);
        fig_runtime_error(state, 0,
            "socket.tcpServer: listen failed: %s", strerror(errno));
        return fig_null();
    }

    return wrap_sock(fd);
}

/* ================================================================
** socket.accept(server) → client sock
** ================================================================ */

static FigValue sock_accept(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.accept(server): expected socket handle");
        return fig_null();
    }

    int sfd = unwrap_sock(args[0]);
    if (sfd < 0) {
        fig_runtime_error(state, 0,
            "socket.accept: invalid socket handle");
        return fig_null();
    }

    struct sockaddr_in client_addr;
    socklen_t client_len = sizeof(client_addr);
    int cfd = accept(sfd, (struct sockaddr *)&client_addr, &client_len);
    if (cfd < 0) {
        fig_runtime_error(state, 0,
            "socket.accept: accept failed: %s", strerror(errno));
        return fig_null();
    }

    return wrap_sock(cfd);
}

/* ================================================================
** socket.udpOpen() → sock
** ================================================================ */

static FigValue sock_udpOpen(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)udata;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.udpOpen: socket creation failed: %s", strerror(errno));
        return fig_null();
    }

    return wrap_sock(fd);
}

/* ================================================================
** socket.udpBind(sock, host, port) → bool
** ================================================================ */

static FigValue sock_udpBind(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[1].type != VAL_STRING || args[2].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "socket.udpBind(sock, host, port): expected handle, string, int");
        return fig_bool(0);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.udpBind: invalid socket handle");
        return fig_bool(0);
    }

    const char *host = args[1].as.string;
    int port = (int)args[2].as.integer;

    struct sockaddr_in addr;
    if (resolve_host(host, port, &addr) < 0) {
        fig_runtime_error(state, 0,
            "socket.udpBind: cannot resolve host '%s'", host);
        return fig_bool(0);
    }

    /* Allow address reuse */
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fig_runtime_error(state, 0,
            "socket.udpBind: bind failed: %s", strerror(errno));
        return fig_bool(0);
    }

    return fig_bool(1);
}

/* ================================================================
** socket.send(sock, data) → int (bytes sent)
** ================================================================ */

static FigValue sock_send(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "socket.send(sock, data): expected handle, string");
        return fig_int(-1);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.send: invalid socket handle");
        return fig_int(-1);
    }

    const char *data = args[1].as.string;
    int len = (int)strlen(data);

    int total = 0;
    while (total < len) {
        int n = (int)send(fd, data + total, len - total, MSG_NOSIGNAL);
        if (n <= 0) {
            if (total > 0) return fig_int(total);
            fig_runtime_error(state, 0,
                "socket.send: send failed: %s", strerror(errno));
            return fig_int(-1);
        }
        total += n;
    }

    return fig_int(total);
}

/* ================================================================
** socket.recv(sock, size?) → string
** ================================================================ */

static FigValue sock_recv(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.recv(sock, size?): expected socket handle");
        return fig_null();
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.recv: invalid socket handle");
        return fig_null();
    }

    int bufsize = 4096;
    if (argc >= 2 && args[1].type == VAL_INT) {
        bufsize = (int)args[1].as.integer;
        if (bufsize <= 0) bufsize = 4096;
        if (bufsize > 1048576) bufsize = 1048576; /* cap at 1MB */
    }

    char *buf = fig_alloc(bufsize + 1);
    int n = (int)recv(fd, buf, bufsize, 0);
    if (n < 0) {
        fig_free(buf);
        fig_runtime_error(state, 0,
            "socket.recv: recv failed: %s", strerror(errno));
        return fig_null();
    }
    buf[n] = '\0';

    FigValue result = fig_string(buf);
    fig_free(buf);
    return result;
}

/* ================================================================
** socket.sendTo(sock, data, host, port) → int
** ================================================================ */

static FigValue sock_sendTo(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 4 || args[1].type != VAL_STRING ||
        args[2].type != VAL_STRING || args[3].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "socket.sendTo(sock, data, host, port): "
            "expected handle, string, string, int");
        return fig_int(-1);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.sendTo: invalid socket handle");
        return fig_int(-1);
    }

    const char *data = args[1].as.string;
    const char *host = args[2].as.string;
    int port = (int)args[3].as.integer;
    int len = (int)strlen(data);

    struct sockaddr_in addr;
    if (resolve_host(host, port, &addr) < 0) {
        fig_runtime_error(state, 0,
            "socket.sendTo: cannot resolve host '%s'", host);
        return fig_int(-1);
    }

    int n = (int)sendto(fd, data, len, 0,
                        (struct sockaddr *)&addr, sizeof(addr));
    if (n < 0) {
        fig_runtime_error(state, 0,
            "socket.sendTo: sendto failed: %s", strerror(errno));
        return fig_int(-1);
    }

    return fig_int(n);
}

/* ================================================================
** socket.recvFrom(sock, size?) → {data, host, port}
** ================================================================ */

static FigValue sock_recvFrom(FigValue *args, int argc,
                              struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.recvFrom(sock, size?): expected socket handle");
        return fig_null();
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.recvFrom: invalid socket handle");
        return fig_null();
    }

    int bufsize = 4096;
    if (argc >= 2 && args[1].type == VAL_INT) {
        bufsize = (int)args[1].as.integer;
        if (bufsize <= 0) bufsize = 4096;
        if (bufsize > 65536) bufsize = 65536; /* UDP max */
    }

    char *buf = fig_alloc(bufsize + 1);
    struct sockaddr_in from_addr;
    socklen_t from_len = sizeof(from_addr);

    int n = (int)recvfrom(fd, buf, bufsize, 0,
                          (struct sockaddr *)&from_addr, &from_len);
    if (n < 0) {
        fig_free(buf);
        fig_runtime_error(state, 0,
            "socket.recvFrom: recvfrom failed: %s", strerror(errno));
        return fig_null();
    }
    buf[n] = '\0';

    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &from_addr.sin_addr, ip, sizeof(ip));

    FigObject *result = fig_object_new();
    fig_object_set(result, "data", fig_string(buf));
    fig_object_set(result, "host", fig_string(ip));
    fig_object_set(result, "port",
                   fig_int((fig_Integer)ntohs(from_addr.sin_port)));

    fig_free(buf);
    return fig_object(result);
}

/* ================================================================
** socket.close(sock) → null
** ================================================================ */

static FigValue sock_close(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.close(sock): expected socket handle");
        return fig_null();
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0, "socket.close: invalid socket handle");
        return fig_null();
    }

    close(fd);
    return fig_null();
}

/* ================================================================
** socket.setTimeout(sock, ms) → bool
** ================================================================ */

static FigValue sock_setTimeout(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0,
            "socket.setTimeout(sock, ms): expected handle, int");
        return fig_bool(0);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.setTimeout: invalid socket handle");
        return fig_bool(0);
    }

    int ms = (int)args[1].as.integer;
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;

    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    return fig_bool(1);
}

/* ================================================================
** socket.setOption(sock, opt, val) → bool
**   opt: "reuseaddr", "keepalive", "nodelay", "broadcast"
** ================================================================ */

static FigValue sock_setOption(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0,
            "socket.setOption(sock, opt, val): expected handle, string, *");
        return fig_bool(0);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.setOption: invalid socket handle");
        return fig_bool(0);
    }

    const char *opt = args[1].as.string;
    int val = 0;
    if (args[2].type == VAL_BOOL)
        val = args[2].as.boolean ? 1 : 0;
    else if (args[2].type == VAL_INT)
        val = (int)args[2].as.integer;

    int level = SOL_SOCKET;
    int optname = 0;

    if (strcmp(opt, "reuseaddr") == 0) {
        optname = SO_REUSEADDR;
    } else if (strcmp(opt, "keepalive") == 0) {
        optname = SO_KEEPALIVE;
    } else if (strcmp(opt, "broadcast") == 0) {
        optname = SO_BROADCAST;
    } else if (strcmp(opt, "nodelay") == 0) {
        level = IPPROTO_TCP;
        optname = TCP_NODELAY;
    } else {
        fig_runtime_error(state, 0,
            "socket.setOption: unknown option '%s' "
            "(valid: reuseaddr, keepalive, nodelay, broadcast)", opt);
        return fig_bool(0);
    }

    if (setsockopt(fd, level, optname, &val, sizeof(val)) < 0) {
        fig_runtime_error(state, 0,
            "socket.setOption: setsockopt failed: %s", strerror(errno));
        return fig_bool(0);
    }

    return fig_bool(1);
}

/* ================================================================
** socket.getAddress(sock) → {host, port}
** ================================================================ */

static FigValue sock_getAddress(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.getAddress(sock): expected socket handle");
        return fig_null();
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.getAddress: invalid socket handle");
        return fig_null();
    }

    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getsockname(fd, (struct sockaddr *)&addr, &len) < 0) {
        fig_runtime_error(state, 0,
            "socket.getAddress: getsockname failed: %s", strerror(errno));
        return fig_null();
    }

    return make_addr_obj(&addr);
}

/* ================================================================
** socket.getPeerAddress(sock) → {host, port}
** ================================================================ */

static FigValue sock_getPeerAddress(FigValue *args, int argc,
                                    struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.getPeerAddress(sock): expected socket handle");
        return fig_null();
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.getPeerAddress: invalid socket handle");
        return fig_null();
    }

    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getpeername(fd, (struct sockaddr *)&addr, &len) < 0) {
        fig_runtime_error(state, 0,
            "socket.getPeerAddress: getpeername failed: %s", strerror(errno));
        return fig_null();
    }

    return make_addr_obj(&addr);
}

/* ================================================================
** socket.listen(sock, backlog?) → bool
** ================================================================ */

static FigValue sock_listen(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0,
            "socket.listen(sock, backlog?): expected socket handle");
        return fig_bool(0);
    }

    int fd = unwrap_sock(args[0]);
    if (fd < 0) {
        fig_runtime_error(state, 0,
            "socket.listen: invalid socket handle");
        return fig_bool(0);
    }

    int backlog = 128;
    if (argc >= 2 && args[1].type == VAL_INT) {
        backlog = (int)args[1].as.integer;
        if (backlog <= 0) backlog = 128;
    }

    if (listen(fd, backlog) < 0) {
        fig_runtime_error(state, 0,
            "socket.listen: listen failed: %s", strerror(errno));
        return fig_bool(0);
    }

    return fig_bool(1);
}

/* ================================================================
** socket.isConnected(sock) → bool
** ================================================================ */

static FigValue sock_isConnected(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(0);

    int fd = unwrap_sock(args[0]);
    if (fd < 0) return fig_bool(0);

    /* Use poll with 0 timeout to check socket state */
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLOUT;
    pfd.revents = 0;

    int ret = poll(&pfd, 1, 0);
    if (ret <= 0) return fig_bool(0);
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return fig_bool(0);

    /* Also check with getpeername — connected sockets have a peer */
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getpeername(fd, (struct sockaddr *)&addr, &len) < 0) {
        return fig_bool(0);
    }

    return fig_bool(1);
}

/* ================================================================
** Module init
** ================================================================ */

FigValue socket_mod_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    fig_object_set(obj, "tcpConnect",
                   fig_native_fn("tcpConnect", sock_tcpConnect, NULL));
    fig_object_set(obj, "tcpServer",
                   fig_native_fn("tcpServer", sock_tcpServer, NULL));
    fig_object_set(obj, "accept",
                   fig_native_fn("accept", sock_accept, NULL));
    fig_object_set(obj, "udpOpen",
                   fig_native_fn("udpOpen", sock_udpOpen, NULL));
    fig_object_set(obj, "udpBind",
                   fig_native_fn("udpBind", sock_udpBind, NULL));
    fig_object_set(obj, "send",
                   fig_native_fn("send", sock_send, NULL));
    fig_object_set(obj, "recv",
                   fig_native_fn("recv", sock_recv, NULL));
    fig_object_set(obj, "sendTo",
                   fig_native_fn("sendTo", sock_sendTo, NULL));
    fig_object_set(obj, "recvFrom",
                   fig_native_fn("recvFrom", sock_recvFrom, NULL));
    fig_object_set(obj, "close",
                   fig_native_fn("close", sock_close, NULL));
    fig_object_set(obj, "setTimeout",
                   fig_native_fn("setTimeout", sock_setTimeout, NULL));
    fig_object_set(obj, "setOption",
                   fig_native_fn("setOption", sock_setOption, NULL));
    fig_object_set(obj, "getAddress",
                   fig_native_fn("getAddress", sock_getAddress, NULL));
    fig_object_set(obj, "getPeerAddress",
                   fig_native_fn("getPeerAddress", sock_getPeerAddress, NULL));
    fig_object_set(obj, "listen",
                   fig_native_fn("listen", sock_listen, NULL));
    fig_object_set(obj, "isConnected",
                   fig_native_fn("isConnected", sock_isConnected, NULL));

    return fig_object(obj);
}
