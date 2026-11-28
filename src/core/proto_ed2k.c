#include "core/protocol.h"
#include "core/proto_ed2k.h"
#include "core/engine.h"
#include "core/storage.h"
#include "util/ed2k_link.h"
#include "util/md4.h"
#include "util/url_parser.h"
#include "util/i18n.h"

/* Standard eD2k / eMule wire protocol constants */
#define ED2K_PROTO_EDONKEY        0xE3U
#define ED2K_PROTO_EMULE          0xC5U

/* Server opcodes (0xE3) */
#define ED2K_OP_LOGINREQUEST      0x01U
#define ED2K_OP_GETSOURCES        0x19U
#define ED2K_OP_SERVERSTATUS      0x34U
#define ED2K_OP_SERVERMESSAGE     0x38U
#define ED2K_OP_IDCHANGE          0x40U
#define ED2K_OP_FOUNDSOURCES      0x42U

/* Client-to-client opcodes (0xE3) */
#define ED2K_OP_HELLO             0x01U
#define ED2K_OP_SENDINGPART       0x46U
#define ED2K_OP_REQUESTPARTS      0x47U
#define ED2K_OP_FILEREQANSNOFIL   0x48U
#define ED2K_OP_END_OF_DOWNLOAD   0x49U
#define ED2K_OP_HELLOANSWER       0x4CU
#define ED2K_OP_SETREQFILEID      0x4FU
#define ED2K_OP_FILESTATUS        0x50U
#define ED2K_OP_HASHSETREQUEST    0x51U
#define ED2K_OP_HASHSETANSWER     0x52U
#define ED2K_OP_STARTUPLOADREQ    0x54U
#define ED2K_OP_ACCEPTUPLOADREQ   0x55U
#define ED2K_OP_OUTOFPARTREQS     0x56U
#define ED2K_OP_REQUESTFILENAME   0x58U
#define ED2K_OP_REQFILENAMEANSWER 0x59U
#define ED2K_OP_QUEUERANKING      0x5CU

/* Extended 64-bit opcodes (0xC5) */
#define ED2K_OP_SENDINGPART_I64   0xA2U
#define ED2K_OP_REQUESTPARTS_I64  0xA4U

#define ED2K_CONNECT_TIMEOUT_MS   5000
#define ED2K_HANDSHAKE_TIMEOUT_MS 5000
#define ED2K_IO_TIMEOUT_MS        10000
#define ED2K_MAX_PACKET_BYTES     (1024U * 1024U)

typedef struct {
    AntEd2kLink     link;
    AntEd2kPeerPool pool;
    uint8_t         client_hash[16];

    /* Guarded by task->lock for instant abort via closesocket() outside lock */
    volatile LONG   all_done_stop;
    SOCKET          probe_sock;
    SOCKET          worker_socks[ANT_MAX_THREADS];
} Ed2kTaskCtx;

typedef struct {
    AntTask *task;
    Ed2kTaskCtx *ctx;
    int thread_idx;
    const AntEngineCallbacks *cb;
} Ed2kWorkerArgs;

static bool g_wsa_started = false;

static inline void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static inline void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static inline void put_le64(uint8_t *p, uint64_t v) {
    put_le32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    put_le32(p + 4, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

static inline uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t get_le64(const uint8_t *p) {
    return (uint64_t)get_le32(p) | ((uint64_t)get_le32(p + 4) << 32);
}

static bool ed2k_global_init(void) {
    if (g_wsa_started) return true;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }
    g_wsa_started = true;
    return true;
}

static void ed2k_global_shutdown(void) {
    if (g_wsa_started) {
        WSACleanup();
        g_wsa_started = false;
    }
}

static bool ed2k_cancelled(AntTask *task) {
    return InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0;
}

static bool ed2k_should_stop(AntTask *task, Ed2kTaskCtx *ctx) {
    if (ed2k_cancelled(task)) return true;
    if (ctx && InterlockedCompareExchange(&ctx->all_done_stop, 0, 0) != 0) return true;
    return false;
}

static void ed2k_sleep_cancelable(AntTask *task, int ms) {
    Ed2kTaskCtx *ctx = (Ed2kTaskCtx *)task->proto_ctx;
    int elapsed = 0;
    while (elapsed < ms) {
        if (ed2k_should_stop(task, ctx)) return;
        int step = (ms - elapsed > 100) ? 100 : (ms - elapsed);
        Sleep((DWORD)step);
        elapsed += step;
    }
}

static void ed2k_generate_client_hash(uint8_t hash[16]) {
    ULONGLONG t = GetTickCount64();
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < 16; i++) {
        t = t * 6364136223846793005ULL + 1442695040888963407ULL + (ULONGLONG)pid + (ULONGLONG)i;
        hash[i] = (uint8_t)((t >> 33) & 0xFFU);
    }
    /* Standard eMule client hash marker bytes */
    hash[5]  = 14;
    hash[14] = 111;
}

void ant_ed2k_pool_init(AntEd2kPeerPool *pool) {
    if (!pool) return;
    memset(pool, 0, sizeof(*pool));
}

bool ant_ed2k_pool_add(AntEd2kPeerPool *pool, const char *host, uint16_t port) {
    if (!pool || !host || !host[0] || port == 0) return false;
    for (int i = 0; i < pool->count; i++) {
        if (_stricmp(pool->peers[i].host, host) == 0 && pool->peers[i].port == port) {
            return false;
        }
    }
    if (pool->count >= ED2K_MAX_PEERS) return false;
    int idx = pool->count++;
    ant_strcpy(pool->peers[idx].host, sizeof(pool->peers[0].host), host);
    pool->peers[idx].port = port;
    pool->in_use[idx] = false;
    pool->dead[idx] = false;
    pool->fail_count[idx] = 0;
    pool->cooldown_until[idx] = 0;
    return true;
}

int ant_ed2k_pool_lease(AntEd2kPeerPool *pool, int start_hint, ULONGLONG now_ms) {
    if (!pool || pool->count <= 0) return -2;
    int alive_count = 0;
    int best_idx = -1;
    int best_fails = 9999;

    for (int k = 0; k < pool->count; k++) {
        int i = (start_hint + k) % pool->count;
        if (pool->dead[i]) continue;
        alive_count++;
        if (pool->in_use[i]) continue;
        if (pool->cooldown_until[i] > now_ms) continue;
        if (pool->fail_count[i] < best_fails) {
            best_fails = pool->fail_count[i];
            best_idx = i;
        }
    }
    if (best_idx >= 0) {
        pool->in_use[best_idx] = true;
        return best_idx;
    }
    return (alive_count == 0) ? -2 : -1;
}

void ant_ed2k_pool_release(AntEd2kPeerPool *pool, int peer_idx, bool succeeded,
                           bool permanent_nofile, ULONGLONG now_ms) {
    if (!pool || peer_idx < 0 || peer_idx >= pool->count) return;
    pool->in_use[peer_idx] = false;
    if (permanent_nofile) {
        pool->dead[peer_idx] = true;
    } else if (succeeded) {
        pool->fail_count[peer_idx] = 0;
        pool->cooldown_until[peer_idx] = 0;
    } else {
        pool->fail_count[peer_idx]++;
        if (pool->fail_count[peer_idx] >= ED2K_MAX_PEER_FAILS) {
            pool->dead[peer_idx] = true;
        } else {
            ULONGLONG wait_ms = (ULONGLONG)(2000 * pool->fail_count[peer_idx]);
            pool->cooldown_until[peer_idx] = now_ms + wait_ms;
        }
    }
}

uint64_t ant_ed2k_cov_apply(uint8_t *cov, uint64_t block_start, uint64_t take,
                            uint64_t live_end_inc, uint64_t p_start, uint64_t p_end,
                            uint64_t *contig_len, uint64_t *out_write_offset, size_t *out_write_len) {
    if (out_write_offset) *out_write_offset = 0;
    if (out_write_len) *out_write_len = 0;
    if (!cov || !contig_len || take == 0 || p_end <= p_start) return 0;

    uint64_t block_end = block_start + take;
    uint64_t cs = (p_start < block_start) ? block_start : p_start;
    uint64_t ce = (p_end > block_end) ? block_end : p_end;
    if (live_end_inc != UINT64_MAX && ce > live_end_inc + 1ULL) {
        ce = live_end_inc + 1ULL;
    }
    if (ce <= cs) return 0;

    size_t slice_len = (size_t)(ce - cs);
    if (out_write_offset) *out_write_offset = cs;
    if (out_write_len) *out_write_len = slice_len;

    size_t rel = (size_t)(cs - block_start);
    uint64_t newly_covered = 0;
    for (size_t k = 0; k < slice_len; k++) {
        if (!cov[rel + k]) {
            cov[rel + k] = 1;
            newly_covered++;
        }
    }
    while (*contig_len < take && cov[*contig_len]) {
        (*contig_len)++;
    }
    return newly_covered;
}

static void ed2k_load_servers_file(AntEd2kEndpoint *servers, int *count, int max_count) {
    wchar_t dir[MAX_PATH] = {0};
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    wchar_t path[MAX_PATH] = {0};
    swprintf(path, MAX_PATH, L"%ls\\ed2k_servers.txt", dir);

    FILE *fp = _wfopen(path, L"r");
    if (!fp) return;

    char line[256];
    while (*count < max_count && fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0' || *p == '#' || *p == '\r' || *p == '\n') continue;
        char *colon = strchr(p, ':');
        if (!colon || colon == p) continue;
        *colon = '\0';
        char *port_s = colon + 1;
        unsigned long port = strtoul(port_s, NULL, 10);
        if (port == 0 || port > 65535UL) continue;
        ant_strcpy(servers[*count].host, sizeof(servers[0].host), p);
        servers[*count].port = (uint16_t)port;
        (*count)++;
    }
    fclose(fp);
}

/* Cancel-aware TCP connect using non-blocking socket + select() */
static SOCKET ed2k_tcp_connect(AntTask *task, const char *host, uint16_t port, int timeout_ms) {
    if (!g_wsa_started && !ed2k_global_init()) return INVALID_SOCKET;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        return INVALID_SOCKET;
    }

    SOCKET sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock == INVALID_SOCKET) {
        freeaddrinfo(res);
        return INVALID_SOCKET;
    }

    u_long nonblock = 1;
    ioctlsocket(sock, FIONBIO, &nonblock);

    int rc = connect(sock, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);

    if (rc == SOCKET_ERROR) {
        int werr = WSAGetLastError();
        if (werr != WSAEWOULDBLOCK && werr != WSAEINPROGRESS) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
        int elapsed = 0;
        bool connected = false;
        while (elapsed < timeout_ms) {
            if (ed2k_should_stop(task, (Ed2kTaskCtx *)task->proto_ctx)) {
                closesocket(sock);
                return INVALID_SOCKET;
            }
            fd_set wfds, efds;
            FD_ZERO(&wfds);
            FD_ZERO(&efds);
            FD_SET(sock, &wfds);
            FD_SET(sock, &efds);
            struct timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 100000; /* 100ms slice */
            int sel = select(0, NULL, &wfds, &efds, &tv);
            if (sel > 0) {
                int so_err = 0;
                int so_len = (int)sizeof(so_err);
                if (FD_ISSET(sock, &wfds) &&
                    getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&so_err, &so_len) == 0 &&
                    so_err == 0) {
                    connected = true;
                }
                break;
            } else if (sel < 0) {
                break;
            }
            elapsed += 100;
        }
        if (!connected) {
            closesocket(sock);
            return INVALID_SOCKET;
        }
    }

    /* Switch back to blocking mode with reasonable SO_RCVTIMEO / SO_SNDTIMEO */
    nonblock = 0;
    ioctlsocket(sock, FIONBIO, &nonblock);
    DWORD io_to = ED2K_IO_TIMEOUT_MS;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char *)&io_to, sizeof(io_to));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char *)&io_to, sizeof(io_to));
    return sock;
}

static bool ed2k_send_all(SOCKET s, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, (const char *)(buf + sent), (int)(len - sent), 0);
        if (n <= 0) return false;
        sent += (size_t)n;
    }
    return true;
}

static bool ed2k_recv_exact(AntTask *task, SOCKET s, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        if (ed2k_cancelled(task)) return false;
        int n = recv(s, (char *)(buf + got), (int)(len - got), 0);
        if (n <= 0) return false;
        got += (size_t)n;
    }
    return true;
}

static bool ed2k_send_packet(SOCKET s, uint8_t proto, uint8_t opcode, const uint8_t *payload, uint32_t payload_len) {
    uint8_t hdr[6];
    hdr[0] = proto;
    put_le32(hdr + 1, payload_len + 1U);
    hdr[5] = opcode;
    if (!ed2k_send_all(s, hdr, 6)) return false;
    if (payload_len > 0 && payload) {
        if (!ed2k_send_all(s, payload, payload_len)) return false;
    }
    return true;
}

/* Receive one eD2k framed packet; caller must free(*out_payload) if non-NULL */
static bool ed2k_recv_packet(AntTask *task, SOCKET s, uint8_t *out_proto, uint8_t *out_opcode,
                             uint8_t **out_payload, uint32_t *out_len) {
    *out_payload = NULL;
    *out_len = 0;
    uint8_t hdr[6];
    if (!ed2k_recv_exact(task, s, hdr, 6)) return false;

    uint8_t proto = hdr[0];
    uint32_t pkt_len = get_le32(hdr + 1);
    uint8_t opcode = hdr[5];

    if (pkt_len == 0 || pkt_len > ED2K_MAX_PACKET_BYTES) return false;
    uint32_t body_len = pkt_len - 1U;

    uint8_t *body = NULL;
    if (body_len > 0) {
        body = (uint8_t *)malloc(body_len);
        if (!body) return false;
        if (!ed2k_recv_exact(task, s, body, body_len)) {
            free(body);
            return false;
        }
    }

    *out_proto = proto;
    *out_opcode = opcode;
    *out_payload = body;
    *out_len = body_len;
    return true;
}

/* Build standard eD2k tags: CT_NAME (0x01) + CT_VERSION (0x11) */
static size_t ed2k_write_basic_tags(uint8_t *buf) {
    size_t pos = 0;
    const char *name = ANT_BRAND_EN_A;
    uint16_t nlen = (uint16_t)strlen(name);

    put_le32(buf + pos, 2); pos += 4; /* tag_count = 2 */

    /* Tag 1: STRING CT_NAME */
    buf[pos++] = 0x02; /* TAGTYPE_STRING */
    put_le16(buf + pos, 1); pos += 2;
    buf[pos++] = 0x01; /* CT_NAME */
    put_le16(buf + pos, nlen); pos += 2;
    memcpy(buf + pos, name, nlen); pos += nlen;

    /* Tag 2: UINT32 CT_VERSION */
    buf[pos++] = 0x03; /* TAGTYPE_UINT32 */
    put_le16(buf + pos, 1); pos += 2;
    buf[pos++] = 0x11; /* CT_VERSION */
    put_le32(buf + pos, 0x3C); pos += 4;
    return pos;
}

static bool ed2k_query_server_sources(AntTask *task, Ed2kTaskCtx *ctx, const AntEd2kEndpoint *srv) {
    SOCKET s = ed2k_tcp_connect(task, srv->host, srv->port, ED2K_CONNECT_TIMEOUT_MS);
    if (s == INVALID_SOCKET) return false;

    EnterCriticalSection(&task->lock);
    ctx->probe_sock = s;
    LeaveCriticalSection(&task->lock);

    /* 1. OP_LOGINREQUEST (0x01) */
    uint8_t login_buf[128];
    size_t pos = 0;
    memcpy(login_buf + pos, ctx->client_hash, 16); pos += 16;
    put_le32(login_buf + pos, 0); pos += 4;       /* client_id = 0 */
    put_le16(login_buf + pos, 4662); pos += 2;    /* tcp port */
    pos += ed2k_write_basic_tags(login_buf + pos);

    bool ok = ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_LOGINREQUEST, login_buf, (uint32_t)pos);

    /* Read login reply packets (OP_IDCHANGE / OP_SERVERMESSAGE / OP_SERVERSTATUS) */
    if (ok) {
        for (int i = 0; i < 16 && !ed2k_cancelled(task); i++) {
            uint8_t proto = 0, op = 0;
            uint8_t *body = NULL;
            uint32_t blen = 0;
            if (!ed2k_recv_packet(task, s, &proto, &op, &body, &blen)) {
                ok = false;
                break;
            }
            free(body);
            if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_IDCHANGE) {
                break;
            }
        }
    }

    /* 2. OP_GETSOURCES (0x19) */
    int found_any = 0;
    if (ok && !ed2k_cancelled(task)) {
        uint8_t gs[24];
        memcpy(gs, ctx->link.file_hash, 16);
        uint32_t fsz32 = (ctx->link.file_size <= 0xFFFFFFFFULL) ? (uint32_t)ctx->link.file_size : 0U;
        put_le32(gs + 16, fsz32);
        if (ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_GETSOURCES, gs, 20)) {
            for (int i = 0; i < 32 && !ed2k_cancelled(task); i++) {
                uint8_t proto = 0, op = 0;
                uint8_t *body = NULL;
                uint32_t blen = 0;
                if (!ed2k_recv_packet(task, s, &proto, &op, &body, &blen)) break;
                if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_FOUNDSOURCES && blen >= 17) {
                    if (memcmp(body, ctx->link.file_hash, 16) == 0) {
                        uint8_t cnt = body[16];
                        size_t off = 17;
                        for (uint8_t k = 0; k < cnt && off + 6 <= blen; k++, off += 6) {
                            uint32_t ip_raw = get_le32(body + off);
                            uint16_t pport = get_le16(body + off + 4);
                            /* HighID / real IPv4 check (>= 1.0.0.0 in LE network representation) */
                            if (ip_raw >= 0x01000000U && pport > 0) {
                                char ip_str[32];
                                snprintf(ip_str, sizeof(ip_str), "%u.%u.%u.%u",
                                         (unsigned)(body[off + 0]),
                                         (unsigned)(body[off + 1]),
                                         (unsigned)(body[off + 2]),
                                         (unsigned)(body[off + 3]));
                                ant_ed2k_pool_add(&ctx->pool, ip_str, pport);
                                found_any++;
                            }
                        }
                    }
                    free(body);
                    break;
                }
                free(body);
            }
        }
    }

    EnterCriticalSection(&task->lock);
    if (ctx->probe_sock == s) ctx->probe_sock = INVALID_SOCKET;
    LeaveCriticalSection(&task->lock);
    closesocket(s);
    return found_any > 0;
}

/* Returns: 1 = accepted upload, 0 = transient failure/timeout, -1 = peer does not have file */
static int ed2k_peer_handshake(AntTask *task, Ed2kTaskCtx *ctx, SOCKET s, int tid,
                               const AntEd2kEndpoint *peer) {
    DWORD hs_to = ED2K_HANDSHAKE_TIMEOUT_MS;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&hs_to, sizeof(hs_to));

    /* 1. OP_HELLO (0x01): [1B hashlen=16][16B hash][4B cid][2B port][tags][4B srv_ip][2B srv_port] */
    uint8_t hello[160];
    size_t pos = 0;
    hello[pos++] = 16;
    memcpy(hello + pos, ctx->client_hash, 16); pos += 16;
    put_le32(hello + pos, 0); pos += 4;
    put_le16(hello + pos, 4662); pos += 2;
    pos += ed2k_write_basic_tags(hello + pos);
    put_le32(hello + pos, 0); pos += 4;
    put_le16(hello + pos, 0); pos += 2;

    if (!ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_HELLO, hello, (uint32_t)pos)) {
        return 0;
    }

    /* Wait for OP_HELLOANSWER (0x4C) */
    bool got_hello = false;
    for (int i = 0; i < 8 && !ed2k_cancelled(task); i++) {
        uint8_t proto = 0, op = 0;
        uint8_t *body = NULL;
        uint32_t blen = 0;
        if (!ed2k_recv_packet(task, s, &proto, &op, &body, &blen)) return 0;
        free(body);
        if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_HELLOANSWER) {
            got_hello = true;
            break;
        }
    }
    if (!got_hello) return 0;

    /* 2. OP_REQUESTFILENAME (0x58) + OP_SETREQFILEID (0x4F) + OP_STARTUPLOADREQ (0x54) */
    if (!ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_REQUESTFILENAME, ctx->link.file_hash, 16)) return 0;
    if (!ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_SETREQFILEID, ctx->link.file_hash, 16)) return 0;
    if (!ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_STARTUPLOADREQ, ctx->link.file_hash, 16)) return 0;

    /* Wait for OP_ACCEPTUPLOADREQ (0x55), handling OP_REQFILENAMEANSWER / OP_FILESTATUS / OP_QUEUERANKING */
    ULONGLONG hs_start = GetTickCount64();
    for (int step = 0; step < 32 && !ed2k_should_stop(task, ctx); step++) {
        if (GetTickCount64() - hs_start > 6000ULL) return 0;
        uint8_t proto = 0, op = 0;
        uint8_t *body = NULL;
        uint32_t blen = 0;
        if (!ed2k_recv_packet(task, s, &proto, &op, &body, &blen)) return 0;

        if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_ACCEPTUPLOADREQ) {
            free(body);
            DWORD io_to = ED2K_IO_TIMEOUT_MS;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&io_to, sizeof(io_to));
            return 1;
        }
        if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_FILEREQANSNOFIL) {
            free(body);
            return -1;
        }
        if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_QUEUERANKING && blen >= 2) {
            uint16_t qr = get_le16(body);
            wchar_t whost[64];
            ant_utf8_to_wide(peer->host, whost, 64);
            EnterCriticalSection(&task->lock);
            task->threads[tid].state = THR_CONNECTING;
            swprintf(task->threads[tid].status_text, 96, L"eD2k %ls:%u QR #%u", whost, (unsigned)peer->port, (unsigned)qr);
            LeaveCriticalSection(&task->lock);
        }
        free(body);
    }
    return 0;
}

static bool ed2k_write_at(HANDLE hFile, uint64_t offset, const uint8_t *data, size_t len) {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)offset;
    if (!SetFilePointerEx(hFile, li, NULL, FILE_BEGIN)) return false;
    size_t written_total = 0;
    while (written_total < len) {
        DWORD chunk = (len - written_total > 0x40000000U) ? 0x40000000U : (DWORD)(len - written_total);
        DWORD wr = 0;
        if (!WriteFile(hFile, data + written_total, chunk, &wr, NULL) || wr == 0) {
            return false;
        }
        written_total += wr;
    }
    return true;
}

/* Pull one segment [current_offset .. end_offset] from an accepted eD2k peer */
static int ed2k_pull_segment(AntTask *task, Ed2kTaskCtx *ctx, SOCKET s, int tid, int seg_idx,
                             HANDLE hFile, const AntEd2kEndpoint *peer) {
    wchar_t whost[64];
    ant_utf8_to_wide(peer->host, whost, 64);

    EnterCriticalSection(&task->lock);
    task->threads[tid].state = THR_DOWNLOADING;
    swprintf(task->threads[tid].status_text, 96, L"eD2k %ls:%u", whost, (unsigned)peer->port);
    LeaveCriticalSection(&task->lock);

    bool use_i64 = (ctx->link.file_size > 0xFFFFFFFFULL);
    const size_t max_batch = (size_t)(3ULL * ED2K_BLOCK_SIZE);
    uint8_t *cov = (uint8_t *)malloc(max_batch);
    if (!cov) return -2;

    int rc = 0;
    while (!ed2k_should_stop(task, ctx)) {
        EnterCriticalSection(&task->lock);
        uint64_t cur = task->segments[seg_idx].current_offset;
        uint64_t end_inc = task->segments[seg_idx].end_offset;
        LeaveCriticalSection(&task->lock);

        if (cur > end_inc) {
            rc = 1; /* Segment complete */
            break;
        }

        /* Pipeline up to 3 contiguous 180 KB blocks (540 KB) per OP_REQUESTPARTS
         * with exact 540 KB byte-coverage tracking (full eMule speed + 100% hole-free). */
        uint64_t req_start[3] = {0, 0, 0};
        uint64_t req_end[3]   = {0, 0, 0};
        uint64_t cursor = cur;
        int req_blocks = 0;
        for (int b = 0; b < 3 && cursor <= end_inc; b++) {
            uint64_t rem = (end_inc - cursor) + 1ULL;
            uint64_t take = (rem > ED2K_BLOCK_SIZE) ? ED2K_BLOCK_SIZE : rem;
            req_start[b] = cursor;
            req_end[b]   = cursor + take; /* exclusive */
            cursor += take;
            req_blocks++;
        }

        uint64_t block_start = req_start[0];
        uint64_t block_end   = req_end[req_blocks - 1];
        uint64_t take        = block_end - block_start;
        memset(cov, 0, (size_t)take);
        uint64_t contig_len = 0;

        if (!use_i64) {
            uint8_t rp[16 + 24];
            memcpy(rp, ctx->link.file_hash, 16);
            put_le32(rp + 16, (uint32_t)req_start[0]);
            put_le32(rp + 20, (uint32_t)req_start[1]);
            put_le32(rp + 24, (uint32_t)req_start[2]);
            put_le32(rp + 28, (uint32_t)req_end[0]);
            put_le32(rp + 32, (uint32_t)req_end[1]);
            put_le32(rp + 36, (uint32_t)req_end[2]);
            if (!ed2k_send_packet(s, ED2K_PROTO_EDONKEY, ED2K_OP_REQUESTPARTS, rp, sizeof(rp))) {
                rc = -1;
                break;
            }
        } else {
            uint8_t rp64[16 + 48];
            memcpy(rp64, ctx->link.file_hash, 16);
            put_le64(rp64 + 16, req_start[0]);
            put_le64(rp64 + 24, req_start[1]);
            put_le64(rp64 + 32, req_start[2]);
            put_le64(rp64 + 40, req_end[0]);
            put_le64(rp64 + 48, req_end[1]);
            put_le64(rp64 + 56, req_end[2]);
            if (!ed2k_send_packet(s, ED2K_PROTO_EMULE, ED2K_OP_REQUESTPARTS_I64, rp64, sizeof(rp64))) {
                rc = -1;
                break;
            }
        }

        /* Receive OP_SENDINGPART frames until contiguous prefix covers [block_start, live_end] */
        bool peer_failed = false;
        bool disk_failed = false;
        while (block_start + contig_len < block_end && !ed2k_should_stop(task, ctx)) {
            uint8_t proto = 0, op = 0;
            uint8_t *body = NULL;
            uint32_t blen = 0;
            if (!ed2k_recv_packet(task, s, &proto, &op, &body, &blen)) {
                peer_failed = true;
                break;
            }

            if (proto == ED2K_PROTO_EDONKEY && (op == ED2K_OP_OUTOFPARTREQS || op == ED2K_OP_END_OF_DOWNLOAD)) {
                free(body);
                peer_failed = true;
                break;
            }

            uint64_t p_start = 0, p_end = 0;
            const uint8_t *pdata = NULL;
            size_t plen = 0;
            bool is_part = false;

            if (proto == ED2K_PROTO_EDONKEY && op == ED2K_OP_SENDINGPART && blen > 24 &&
                memcmp(body, ctx->link.file_hash, 16) == 0) {
                p_start = get_le32(body + 16);
                p_end   = get_le32(body + 20);
                pdata   = body + 24;
                plen    = blen - 24;
                is_part = true;
            } else if (proto == ED2K_PROTO_EMULE && op == ED2K_OP_SENDINGPART_I64 && blen > 32 &&
                       memcmp(body, ctx->link.file_hash, 16) == 0) {
                p_start = get_le64(body + 16);
                p_end   = get_le64(body + 24);
                pdata   = body + 32;
                plen    = blen - 32;
                is_part = true;
            }

            if (is_part && p_end > p_start && (size_t)(p_end - p_start) == plen) {
                EnterCriticalSection(&task->lock);
                uint64_t live_end = task->segments[seg_idx].end_offset;
                LeaveCriticalSection(&task->lock);

                uint64_t write_off = 0;
                size_t write_len = 0;
                uint64_t newly_covered = ant_ed2k_cov_apply(cov, block_start, take, live_end,
                                                            p_start, p_end, &contig_len,
                                                            &write_off, &write_len);
                if (write_len > 0) {
                    size_t slice_off = (size_t)(write_off - p_start);
                    if (!ed2k_write_at(hFile, write_off, pdata + slice_off, write_len)) {
                        free(body);
                        disk_failed = true;
                        break;
                    }

                    uint64_t new_pos = block_start + contig_len;
                    EnterCriticalSection(&task->lock);
                    if (new_pos > task->segments[seg_idx].current_offset) {
                        task->segments[seg_idx].current_offset = new_pos;
                        task->threads[tid].seg_current = new_pos;
                    }
                    task->threads[tid].seg_end = task->segments[seg_idx].end_offset;
                    if (newly_covered > 0) {
                        task->threads[tid].total_bytes += newly_covered;
                        ant_speed_meter_add_bytes(&task->total_speed, newly_covered);
                        ant_speed_meter_add_bytes(&task->threads[tid].speed, newly_covered);
                    }
                    live_end = task->segments[seg_idx].end_offset;
                    LeaveCriticalSection(&task->lock);

                    if (new_pos > live_end) {
                        free(body);
                        free(cov);
                        return 1; /* Completed (possibly stolen/truncated) segment */
                    }
                }
            }
            free(body);
        }

        if (disk_failed) {
            rc = -2;
            break;
        }
        if (peer_failed) {
            rc = -1;
            break;
        }
    }

    free(cov);
    return rc;
}

static bool ed2k_all_segments_done_locked(const AntTask *task) {
    if (!task || task->segment_count <= 0) return false;
    for (int i = 0; i < task->segment_count; i++) {
        if (task->segments[i].state != SEG_DONE) return false;
    }
    return true;
}

static unsigned __stdcall ed2k_worker_thread_proc(void *param) {
    Ed2kWorkerArgs *wa = (Ed2kWorkerArgs *)param;
    AntTask *task = wa->task;
    Ed2kTaskCtx *ctx = wa->ctx;
    int tid = wa->thread_idx;
    const AntEngineCallbacks *cb = wa->cb;
    free(wa);

    HANDLE hFile = CreateFileW(task->part_path, GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        EnterCriticalSection(&task->lock);
        task->threads[tid].state = THR_ERROR;
        swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_ERR_OPEN_TEMP), err);
        LeaveCriticalSection(&task->lock);
        return 1;
    }

    SOCKET live_sock = INVALID_SOCKET;
    int live_peer_idx = -1;
    AntEd2kEndpoint live_peer;
    memset(&live_peer, 0, sizeof(live_peer));
    int hint = tid;
    bool disk_fatal = false;

    while (!ed2k_should_stop(task, ctx) && !disk_fatal) {
        /* 1. Ensure we hold an exclusive, accepted eD2k peer connection (reuse across segments!) */
        while (live_sock == INVALID_SOCKET && !ed2k_should_stop(task, ctx)) {
            EnterCriticalSection(&task->lock);
            bool finished = ed2k_all_segments_done_locked(task);
            int p_idx = finished ? -2 : ant_ed2k_pool_lease(&ctx->pool, hint, GetTickCount64());
            if (p_idx >= 0) {
                live_peer = ctx->pool.peers[p_idx];
                hint = p_idx + 1;
                wchar_t whost[64];
                ant_utf8_to_wide(live_peer.host, whost, 64);
                task->threads[tid].state = THR_CONNECTING;
                swprintf(task->threads[tid].status_text, 96, L"eD2k %ls:%u...", whost, (unsigned)live_peer.port);
            }
            LeaveCriticalSection(&task->lock);

            if (finished) break;
            if (p_idx == -2) {
                /* All peers permanently dead */
                goto worker_exit;
            }
            if (p_idx == -1) {
                /* All alive peers currently leased by other workers or cooling down */
                EnterCriticalSection(&task->lock);
                task->threads[tid].state = THR_IDLE;
                ant_wstrcpy(task->threads[tid].status_text, 96, L"Waiting for peer...");
                LeaveCriticalSection(&task->lock);
                ed2k_sleep_cancelable(task, 400);
                continue;
            }

            SOCKET sock = ed2k_tcp_connect(task, live_peer.host, live_peer.port, ED2K_CONNECT_TIMEOUT_MS);
            if (sock == INVALID_SOCKET) {
                EnterCriticalSection(&task->lock);
                ant_ed2k_pool_release(&ctx->pool, p_idx, false, false, GetTickCount64());
                LeaveCriticalSection(&task->lock);
                ed2k_sleep_cancelable(task, 250);
                continue;
            }

            EnterCriticalSection(&task->lock);
            ctx->worker_socks[tid] = sock;
            LeaveCriticalSection(&task->lock);

            int hs = ed2k_peer_handshake(task, ctx, sock, tid, &live_peer);
            if (hs == 1) {
                live_sock = sock;
                live_peer_idx = p_idx;
                wchar_t whost[64];
                ant_utf8_to_wide(live_peer.host, whost, 64);
                ant_log_add(&task->log, tid, ANT_LOG_INFO, L"eD2k peer accepted upload: %ls:%u",
                            whost, (unsigned)live_peer.port);
            } else {
                EnterCriticalSection(&task->lock);
                if (ctx->worker_socks[tid] == sock) ctx->worker_socks[tid] = INVALID_SOCKET;
                ant_ed2k_pool_release(&ctx->pool, p_idx, false, hs == -1, GetTickCount64());
                LeaveCriticalSection(&task->lock);
                closesocket(sock);
                ed2k_sleep_cancelable(task, 250);
            }
        }

        if (ed2k_cancelled(task) || live_sock == INVALID_SOCKET) break;

        /* 2. Acquire next PENDING or dynamically stolen segment on our live accepted connection */
        bool stolen = false;
        bool all_done_now = false;
        EnterCriticalSection(&task->lock);
        int seg_idx = ant_engine_acquire_segment_locked(task, tid, &stolen);
        if (seg_idx >= 0) {
            task->threads[tid].active_seg_idx = seg_idx;
            task->threads[tid].seg_start = task->segments[seg_idx].start_offset;
            task->threads[tid].seg_current = task->segments[seg_idx].current_offset;
            task->threads[tid].seg_end = task->segments[seg_idx].end_offset;
        } else {
            all_done_now = ed2k_all_segments_done_locked(task);
        }
        LeaveCriticalSection(&task->lock);

        if (seg_idx < 0) {
            if (all_done_now) {
                break; /* Every segment is truly SEG_DONE */
            }
            /* Another worker is still working on a small (<512KB) segment; stay ready to rescue if its peer drops */
            ed2k_sleep_cancelable(task, 300);
            continue;
        }

        if (stolen && cb && cb->save_meta) {
            cb->save_meta(task);
        }

        /* 3. Pull segment over the live connection */
        uint64_t bytes_before = task->threads[tid].total_bytes;
        int r = ed2k_pull_segment(task, ctx, live_sock, tid, seg_idx, hFile, &live_peer);
        bool made_progress = (task->threads[tid].total_bytes > bytes_before);

        if (r == 1) {
            EnterCriticalSection(&task->lock);
            task->segments[seg_idx].state = SEG_DONE;
            task->threads[tid].segments_completed++;
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, tid, ANT_LOG_OK, ant_tr(STR_ENG_LOG_SEG_DONE), task->segments[seg_idx].id);
            if (cb && cb->save_meta) cb->save_meta(task);
            /* Keep live_sock open and loop immediately for the next segment! */
        } else if (r == -2) {
            EnterCriticalSection(&task->lock);
            task->segments[seg_idx].state = SEG_ERROR;
            task->threads[tid].state = THR_ERROR;
            ant_wstrcpy(task->threads[tid].status_text, 96, L"Disk write error");
            if (task->error_msg[0] == L'\0') {
                ant_wstrcpy(task->error_msg, 256, L"Disk write error during eD2k download");
            }
            LeaveCriticalSection(&task->lock);
            disk_fatal = true;
        } else {
            /* Peer dropped / paused / out-of-part-reqs: return unfinished segment smoothly to SEG_PENDING! */
            EnterCriticalSection(&task->lock);
            if (task->segments[seg_idx].state == SEG_ACTIVE) {
                task->segments[seg_idx].state = SEG_PENDING;
                task->segments[seg_idx].owner_thread = -1;
            }
            if (ctx->worker_socks[tid] == live_sock) ctx->worker_socks[tid] = INVALID_SOCKET;
            ant_ed2k_pool_release(&ctx->pool, live_peer_idx, made_progress, false, GetTickCount64());
            LeaveCriticalSection(&task->lock);
            closesocket(live_sock);
            live_sock = INVALID_SOCKET;
            live_peer_idx = -1;

            if (ed2k_cancelled(task)) {
                EnterCriticalSection(&task->lock);
                task->threads[tid].state = THR_PAUSED;
                ant_wstrcpy(task->threads[tid].status_text, 96, ant_tr(STR_THR_ST_PAUSED));
                LeaveCriticalSection(&task->lock);
                break;
            }
        }
    }

worker_exit:
    if (live_sock != INVALID_SOCKET) {
        EnterCriticalSection(&task->lock);
        if (ctx->worker_socks[tid] == live_sock) ctx->worker_socks[tid] = INVALID_SOCKET;
        ant_ed2k_pool_release(&ctx->pool, live_peer_idx, true, false, GetTickCount64());
        LeaveCriticalSection(&task->lock);
        closesocket(live_sock);
    }

    FlushFileBuffers(hFile);
    CloseHandle(hFile);

    EnterCriticalSection(&task->lock);
    if (!disk_fatal && !ed2k_cancelled(task)) {
        task->threads[tid].active_seg_idx = -1;
        task->threads[tid].state = THR_DONE;
        ant_wstrcpy(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_ALL_DONE));
    }
    if (task->active_threads > 0) task->active_threads--;
    LeaveCriticalSection(&task->lock);
    return 0;
}

static bool proto_ed2k_extract_uri_info(const wchar_t *uri, AntUriInfo *out_info) {
    if (!uri || !out_info) return false;
    AntEd2kLink link;
    if (!ant_ed2k_parse_link(uri, &link)) return false;

    memset(out_info, 0, sizeof(*out_info));
    out_info->protocol = ANT_PROTO_ED2K;
    ant_wstrcpy(out_info->filename, MAX_PATH, link.filename);
    out_info->known_size = link.file_size;
    memcpy(out_info->content_hash, link.file_hash, 16);
    out_info->content_hash_len = 16;
    return true;
}

static bool proto_ed2k_is_clipboard_downloadable(const wchar_t *uri, const wchar_t *ext_list) {
    (void)ext_list;
    AntEd2kLink link;
    return ant_ed2k_parse_link(uri, &link);
}

static void proto_ed2k_cleanup_task_state(AntTask *task) {
    if (!task) return;
    Ed2kTaskCtx *ctx = (Ed2kTaskCtx *)task->proto_ctx;
    if (ctx) {
        free(ctx);
        task->proto_ctx = NULL;
    }
}

static void proto_ed2k_abort_task(AntTask *task) {
    if (!task) return;
    SOCKET socks[ANT_MAX_THREADS + 1];
    int count = 0;

    EnterCriticalSection(&task->lock);
    Ed2kTaskCtx *ctx = (Ed2kTaskCtx *)task->proto_ctx;
    if (ctx) {
        if (ctx->probe_sock != INVALID_SOCKET) {
            socks[count++] = ctx->probe_sock;
            ctx->probe_sock = INVALID_SOCKET;
        }
        for (int i = 0; i < ANT_MAX_THREADS; i++) {
            if (ctx->worker_socks[i] != INVALID_SOCKET) {
                socks[count++] = ctx->worker_socks[i];
                ctx->worker_socks[i] = INVALID_SOCKET;
            }
        }
    }
    LeaveCriticalSection(&task->lock);

    for (int i = 0; i < count; i++) {
        shutdown(socks[i], SD_BOTH);
        closesocket(socks[i]);
    }
}

static void proto_ed2k_run_task(AntTask *task, const AntEngineCallbacks *cb) {
    EnterCriticalSection(&task->lock);
    task->error_msg[0] = L'\0';
    Ed2kTaskCtx *ctx = (Ed2kTaskCtx *)task->proto_ctx;
    if (!ctx) {
        ctx = (Ed2kTaskCtx *)calloc(1, sizeof(Ed2kTaskCtx));
        if (ctx) {
            ctx->probe_sock = INVALID_SOCKET;
            for (int i = 0; i < ANT_MAX_THREADS; i++) ctx->worker_socks[i] = INVALID_SOCKET;
            ed2k_generate_client_hash(ctx->client_hash);
            task->proto_ctx = ctx;
        }
    }
    LeaveCriticalSection(&task->lock);

    if (!ctx) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"Out of memory initializing eD2k context");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    if (!ant_ed2k_parse_link(task->url, &ctx->link)) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"Invalid ed2k:// link format");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    EnterCriticalSection(&task->lock);
    task->status = TASK_PROBING;
    task->total_size = ctx->link.file_size;
    task->supports_range = true;
    memcpy(task->content_hash, ctx->link.file_hash, 16);
    task->content_hash_len = 16;
    if (!task->custom_filename && ctx->link.filename[0]) {
        ant_wstrcpy(task->filename, MAX_PATH, ctx->link.filename);
        ant_task_rebuild_paths(task);
    }
    bool can_resume = task->probed && task->segment_count > 0 && cb->check_part_valid(task);
    if (can_resume) {
        for (int i = 0; i < task->segment_count; i++) {
            if (task->segments[i].state != SEG_DONE) {
                task->segments[i].state = SEG_PENDING;
            }
        }
    }
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);

    /* Discover peers: 1) embedded link sources, 2) link servers & ed2k_servers.txt */
    ant_ed2k_pool_init(&ctx->pool);
    for (int i = 0; i < ctx->link.source_count; i++) {
        ant_ed2k_pool_add(&ctx->pool, ctx->link.sources[i].host, ctx->link.sources[i].port);
    }

    AntEd2kEndpoint servers[ANT_ED2K_MAX_ENDPOINTS * 2];
    int server_count = 0;
    for (int i = 0; i < ctx->link.server_count && server_count < ANT_ED2K_MAX_ENDPOINTS * 2; i++) {
        servers[server_count++] = ctx->link.servers[i];
    }
    ed2k_load_servers_file(servers, &server_count, ANT_ED2K_MAX_ENDPOINTS * 2);

    /* Built-in fallback public eD2k servers when link has no direct sources & no custom server list */
    if (server_count == 0 && ctx->pool.count == 0) {
        static const AntEd2kEndpoint default_servers[] = {
            { "85.17.116.222",  6082 }, /* ed2k-rust */
            { "176.123.5.89",   4725 }, /* eMule Sunrise */
            { "176.125.242.230", 5555 }, /* emule-qt eNode */
            { "91.208.162.87",  4232 }  /* Sharing-Devils No.4 */
        };
        for (int i = 0; i < (int)(sizeof(default_servers) / sizeof(default_servers[0])); i++) {
            servers[server_count++] = default_servers[i];
        }
    }

    for (int i = 0; i < server_count && !ed2k_cancelled(task); i++) {
        wchar_t wsrv[64];
        ant_utf8_to_wide(servers[i].host, wsrv, 64);
        ant_log_add(&task->log, -1, ANT_LOG_INFO, L"eD2k querying server %ls:%u for sources...",
                    wsrv, (unsigned)servers[i].port);
        ed2k_query_server_sources(task, ctx, &servers[i]);
        if (ctx->pool.count >= 5) break;
    }

    if (ed2k_cancelled(task)) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_STATE_CHANGED);
        return;
    }

    if (ctx->pool.count == 0) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256,
                    L"No eD2k peers found. Include |sources,ip:port|/ or configure ed2k_servers.txt.");
        LeaveCriticalSection(&task->lock);
        ant_log_add(&task->log, -1, ANT_LOG_ERR, L"%ls", task->error_msg);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    ant_log_add(&task->log, -1, ANT_LOG_OK, L"eD2k discovered %d peer source(s) for %ls",
                ctx->pool.count, task->filename);

    if (!can_resume) {
        EnterCriticalSection(&task->lock);
        ant_engine_init_segments(task);
        task->probed = true;
        LeaveCriticalSection(&task->lock);

        cb->post_event(task, ANT_EVT_FILENAME_READY);

        wchar_t alloc_err[256] = {0};
        if (!cb->preallocate(task->part_path, task->total_size, alloc_err, 256)) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, alloc_err);
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }
        cb->save_meta(task);
    }

    /* Cap active eD2k workers to unique peer count (prevents duplicate IP connections kicked by eMule!) */
    int num_workers = task->configured_threads;
    if (num_workers > ctx->pool.count) {
        num_workers = ctx->pool.count;
    }
    if (num_workers < 1) num_workers = 1;
    if (num_workers > ANT_MAX_THREADS) num_workers = ANT_MAX_THREADS;

    HANDLE worker_handles[ANT_MAX_THREADS];
    int spawned = 0;

    EnterCriticalSection(&task->lock);
    InterlockedExchange(&ctx->all_done_stop, 0);
    task->status = TASK_DOWNLOADING;
    task->active_threads = 0;
    ant_speed_meter_reset(&task->total_speed);
    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        task->threads[i].hThread = NULL;
        task->threads[i].hRequest = NULL;
        task->threads[i].active_seg_idx = -1;
        ant_speed_meter_reset(&task->threads[i].speed);
        if (i < num_workers) {
            task->threads[i].state = THR_CONNECTING;
            ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_ENG_THR_STARTING));
        } else {
            task->threads[i].state = THR_IDLE;
            ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_ENG_THR_DISABLED));
        }
    }
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);

    for (int i = 0; i < num_workers; i++) {
        Ed2kWorkerArgs *wa = (Ed2kWorkerArgs *)malloc(sizeof(Ed2kWorkerArgs));
        if (!wa) continue;
        wa->task = task;
        wa->ctx = ctx;
        wa->thread_idx = i;
        wa->cb = cb;
        uintptr_t ht = _beginthreadex(NULL, 0, ed2k_worker_thread_proc, wa, 0, NULL);
        if (ht != 0) {
            worker_handles[spawned++] = (HANDLE)ht;
            EnterCriticalSection(&task->lock);
            task->threads[i].hThread = (HANDLE)ht;
            task->active_threads++;
            LeaveCriticalSection(&task->lock);
        } else {
            free(wa);
        }
    }

    ULONGLONG last_save = GetTickCount64();
    bool signaled_done = false;
    while (spawned > 0) {
        DWORD wr = WaitForMultipleObjects((DWORD)spawned, worker_handles, TRUE, 200);
        bool all_done_tick = false;
        EnterCriticalSection(&task->lock);
        ant_speed_meter_tick(&task->total_speed);
        for (int i = 0; i < num_workers; i++) {
            ant_speed_meter_tick(&task->threads[i].speed);
        }
        all_done_tick = ed2k_all_segments_done_locked(task);
        LeaveCriticalSection(&task->lock);

        /* As soon as all segments are SEG_DONE, unblock any lingering queued/handshaking peer sockets immediately */
        if (all_done_tick && !signaled_done) {
            signaled_done = true;
            InterlockedExchange(&ctx->all_done_stop, 1);
            proto_ed2k_abort_task(task);
        }

        ULONGLONG now = GetTickCount64();
        if (now - last_save >= 2000) {
            cb->save_meta(task);
            last_save = now;
        }
        if (wr != WAIT_TIMEOUT) break;
    }

    for (int i = 0; i < spawned; i++) CloseHandle(worker_handles[i]);
    EnterCriticalSection(&task->lock);
    for (int i = 0; i < ANT_MAX_THREADS; i++) task->threads[i].hThread = NULL;
    task->active_threads = 0;
    LeaveCriticalSection(&task->lock);

    bool all_done = (task->segment_count > 0);
    bool has_error = false;
    EnterCriticalSection(&task->lock);
    for (int i = 0; i < task->segment_count; i++) {
        if (task->segments[i].state != SEG_DONE) all_done = false;
        if (task->segments[i].state == SEG_ERROR) has_error = true;
    }
    /* If all workers exited without cancel and work remains, mark error clearly */
    if (!all_done && !ed2k_cancelled(task) && !has_error) {
        has_error = true;
        if (task->error_msg[0] == L'\0') {
            ant_wstrcpy(task->error_msg, 256, L"All eD2k peers disconnected or refused transfer");
        }
    }
    LeaveCriticalSection(&task->lock);

    if (all_done) {
        /* Cryptographic eD2k MD4 integrity verification before finalizing */
        uint8_t actual_hash[16];
        if (!ant_ed2k_compute_file_hash(task->part_path, actual_hash) ||
            memcmp(actual_hash, ctx->link.file_hash, 16) != 0) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, L"eD2k MD4 hash verification failed (corrupted data)");
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, -1, ANT_LOG_ERR, L"%ls", task->error_msg);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }

        ant_log_add(&task->log, -1, ANT_LOG_OK, L"eD2k MD4 integrity check passed.");
        wchar_t fin_err[256] = {0};
        if (cb->finalize(task, fin_err, 256)) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_COMPLETED;
            for (int i = 0; i < num_workers; i++) {
                task->threads[i].state = THR_DONE;
                ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_THR_ST_DONE));
            }
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, -1, ANT_LOG_OK, ant_tr(STR_ENG_LOG_COMPLETED), task->full_path);
            cb->post_event(task, ANT_EVT_COMPLETED);
        } else {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, fin_err);
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
        }
    } else if (ed2k_cancelled(task)) {
        cb->save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        ant_log_add(&task->log, -1, ANT_LOG_INFO, L"%ls", ant_tr(STR_ENG_LOG_PAUSED_SAVED));
        cb->post_event(task, ANT_EVT_STATE_CHANGED);
    } else if (has_error) {
        cb->save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        if (task->error_msg[0] == L'\0') {
            ant_wstrcpy(task->error_msg, 256, ant_tr(STR_ENG_ERR_PARTIAL_FAIL));
        }
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
    } else {
        cb->save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_STATE_CHANGED);
    }
}

static const AntProtocolHandler g_proto_ed2k = {
    .id                        = ANT_PROTO_ED2K,
    .name                      = "eD2k",
    .display_name              = L"eD2k",
    .capabilities              = ANT_PROTO_CAP_RANGE | ANT_PROTO_CAP_P2P | ANT_PROTO_CAP_HASH_VERIFY,
    .global_init               = ed2k_global_init,
    .global_shutdown           = ed2k_global_shutdown,
    .can_handle_uri            = ant_is_ed2k_url,
    .extract_uri_info          = proto_ed2k_extract_uri_info,
    .is_clipboard_downloadable = proto_ed2k_is_clipboard_downloadable,
    .run_task                  = proto_ed2k_run_task,
    .abort_task                = proto_ed2k_abort_task,
    .cleanup_task_state        = proto_ed2k_cleanup_task_state
};

const AntProtocolHandler *ant_proto_ed2k_handler(void) {
    return &g_proto_ed2k;
}
