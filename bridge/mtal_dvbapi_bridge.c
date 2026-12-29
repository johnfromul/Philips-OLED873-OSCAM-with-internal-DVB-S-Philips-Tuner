/**
 * mtal_dvbapi_bridge.c — Live OSCam dvbapi v2 <-> MediaTek MTAL (MT5891) HW descrambler bridge
 *
 * Target: Philips 65OLED873/12 (TPM171E / MediaTek MT5891, Android 8.0, armeabi-v7a)
 *
 * Live-verified pipeline on Philips TPM171E (DVB-S):
 *   1. Monitors active MTAL PID table (MTDMX_GetPid / MTDMX_GetScrambleState)
 *      - ePidType: 0=PCR, 1=PSI, 4=Video, 5=Audio
 *      - ScrambleState: 0=clear, 1=scrambled
 *   2. Snoops live PMT section from dtv_svc's active PMT pidx via CB_RegCbFunc(40)
 *      + read-only MTDMX_PSI_GetBuffer (without unlocking dtv_svc's buffer)
 *   3. Converts PMT -> EN 50221 CA_PMT and sends to OSCam over dvbapi v2 (127.0.0.1:9001)
 *   4. Services OSCam DVBAPI_DMX_SET_FILTER / DMX_STOP using free MTAL pidx/fidx slots:
 *      ConnectInfo -> ConnectFilter -> SetPid(0x04/0x02/0x08) -> SetGenericFilter -> SetPid(0x01)
 *      Software post-filter matches Linux DVB filter/mask/mode bytes [1..15] on section[3..17]
 *   5. Sends captured ECM/EMM sections to OSCam via DVBAPI_FILTER_DATA
 *   6. Programs returned Even/Odd 8-byte CW keys into MT5891 HW DVB-CSA descrambler via
 *      MTDMX_SetDVBKey() and binds ES PIDs via MTDMX_SetDescramblPid(pidx, 5 (DVB-CSA), idx)
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

/* ============================================================
 * OSCam dvbapi protocol v2 constants
 * ============================================================ */
#define DVBAPI_PROTO_VER           2
#define DVBAPI_CA_SET_DESCR        0x40106F86u
#define DVBAPI_CA_SET_PID          0x40086F87u
#define DVBAPI_CA_SET_DESCR_MODE   0x400C6F88u
#define DVBAPI_CA_SET_DESCR_DATA   0x40186F89u
#define DVBAPI_DMX_STOP            0x00006F2Au
#define DVBAPI_DMX_SET_FILTER      0x403C6F2Bu
#define DVBAPI_AOT_CA_PMT          0x9F803200u
#define DVBAPI_AOT_CA_STOP         0x9F803F04u
#define DVBAPI_FILTER_DATA         0xFFFF0000u
#define DVBAPI_CLIENT_INFO         0xFFFF0001u
#define DVBAPI_SERVER_INFO         0xFFFF0002u
#define DVBAPI_ECM_INFO            0xFFFF0003u

#define DMX_CHECK_CRC              1u
#define DMX_ONESHOT                2u

#define CA_PMT_LIST_ONLY           0x03
#define CA_PMT_CMD_OK_DESCRAMBLING 0x01

/* MediaTek MT5891 HW descrambler mode enum (verified from libmtal.so @ 0xa430c) */
#define MTDMX_DESC_MODE_NONE       0
#define MTDMX_DESC_MODE_DES_ECB    1
#define MTDMX_DESC_MODE_DVB        5
#define MTDMX_DESC_MODE_AES_CBC    10

#define MAX_FILTERS                16
#define MAX_PIDX                   96
#define MAX_ES_PIDS                16

/* ============================================================
 * MediaTek MTAL (libmtal.so) dynamic interface
 * ============================================================ */
typedef int (*T_OpenMtal)(void);
typedef int (*T_CloseMtal)(void);
typedef int (*T_GetMtalFd)(void);
typedef int (*T_CB_Init)(void);
typedef int (*T_CB_Reg)(int cbId, int subId, void* fn);
typedef int (*T_CB_Unreg)(int cbId, void* fn);
typedef int (*T_ConnInfo)(uint8_t pidx, const void* info);
typedef int (*T_DiscInfo)(uint8_t pidx);
typedef int (*T_ConnFlt)(uint8_t fidx, uint8_t flag);
typedef int (*T_DiscFlt)(uint8_t fidx);
typedef int (*T_GetPid)(uint8_t pidx, uint32_t flags, void* prPid);
typedef int (*T_SetPid)(uint8_t pidx, uint32_t flags, const void* prPid);
typedef int (*T_FreePid)(uint8_t pidx);
typedef int (*T_SetGenFlt)(uint8_t fidx, uint32_t flags, const void* prFlt);
typedef int (*T_GetScramble)(uint8_t pidx, uint32_t* peState);
typedef int (*T_GetCounters)(uint8_t pidx, uint32_t* prCounters);
typedef int (*T_GetPktStatus)(uint8_t tsIdx, uint32_t periodMs, uint32_t* rcv, uint32_t* drop);
typedef int (*T_SetDVBKey)(uint8_t keyIdx, int fgEven, const uint8_t* key8);
typedef int (*T_SetDescramblPid)(uint8_t pidx, int eDescMode, uint8_t keyIdx);
typedef int (*T_PsiGetBuf)(uint8_t pidx, uint8_t serial, uint64_t frameAddr,
                           uint64_t skipSize, uint64_t copySize, uint8_t* dst);
typedef int (*T_PsiUnlockBuf)(uint8_t pidx, uint8_t serial, uint64_t size, uint64_t frameAddr);

typedef struct {
    uint8_t  u1TsIndex;
    uint8_t  _pad[3];
    uint32_t eConnType;
} MtdmxConnInfo;

typedef struct {
    uint8_t  fgEnable;          /* +0x00 */
    uint8_t  fgAllocateBuffer;  /* +0x01 */
    uint16_t u2Pid;             /* +0x02 */
    uint32_t _pad04;            /* +0x04 */
    uint64_t u4BufAddr;         /* +0x08 */
    uint64_t u4BufSize;         /* +0x10 */
    uint32_t ePidType;          /* +0x18 (0=PCR, 1=PSI, 4=Video, 5=Audio) */
    uint32_t pfnNotify;         /* +0x1c */
    uint32_t pvNotifyTag;       /* +0x20 */
    uint32_t pfnScramble;       /* +0x24 */
    uint32_t pvScrambleTag;     /* +0x28 */
    uint8_t  u1DeviceId;        /* +0x2c */
    uint8_t  u1ChannelId;       /* +0x2d */
    uint8_t  u1TsIndex;         /* +0x2e */
    uint8_t  _rest[9];          /* +0x2f..0x37 */
} __attribute__((packed)) MtdmxPid;

typedef struct {
    uint8_t fgEnable;           /* +0x00 */
    uint8_t fgCheckCrc;         /* +0x01 */
    uint8_t eMode;              /* +0x02 */
    uint8_t u1Pidx;             /* +0x03 */
    uint8_t u1Offset;           /* +0x04 */
    uint8_t au1Data[16];        /* +0x05 */
    uint8_t au1Mask[16];        /* +0x15 */
    uint8_t au1Mode[16];        /* +0x25 */
} __attribute__((packed)) MtdmxGenFilter;

typedef struct {
    void*             lib;
    T_OpenMtal        open_mtal;
    T_CloseMtal       close_mtal;
    T_GetMtalFd       get_fd;
    T_CB_Init         cb_init;
    T_CB_Reg          cb_reg;
    T_CB_Unreg        cb_unreg;
    T_ConnInfo        conn_info;
    T_DiscInfo        disc_info;
    T_ConnFlt         conn_flt;
    T_DiscFlt         disc_flt;
    T_GetPid          get_pid;
    T_SetPid          set_pid;
    T_FreePid         free_pid;
    T_SetGenFlt       set_gen_flt;
    T_GetScramble     get_scramble;
    T_GetScramble     get_raw_scramble;
    T_GetCounters     get_counters;
    T_GetPktStatus    get_pkt_status;
    T_SetDVBKey       set_dvb_key;
    T_SetDescramblPid set_descrambl_pid;
    T_PsiGetBuf       psi_get_buf;
    T_PsiUnlockBuf    psi_unlock_buf;
} MtalApi;

typedef struct {
    int      active;
    uint8_t  demux_id;
    uint8_t  filter_num;
    uint16_t pid;
    uint32_t flags;
    uint8_t  mtal_pidx;
    uint8_t  mtal_fidx;
    uint8_t  filter[16];
    uint8_t  mask[16];
    uint8_t  mode[16];
    uint8_t  last_sec[512];
    size_t   last_sec_len;
} ActiveFilter;

typedef struct {
    int      active;
    uint8_t  ts_index;
    uint8_t  pmt_pidx;
    uint16_t pmt_pid;
    int      es_count;
    uint16_t es_pids[MAX_ES_PIDS];
    uint8_t  es_pidxs[MAX_ES_PIDS];
} ChannelState;

/* ============================================================
 * Globals & bounded rotating logger
 * ============================================================ */
static volatile sig_atomic_t g_running = 1;
static int g_verbose = 0;
static const char* g_log_path = NULL;
static size_t g_max_log_bytes = 512 * 1024;
static FILE* g_log_fp = NULL;
/* Both the main loop and the MTAL callback can log during rotation. */
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_sock_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_dvbapi_fd = -1;

static MtalApi      g_mtal;
static ActiveFilter g_filters[MAX_FILTERS];
static ChannelState g_cur_chan;

/* Live PMT capture handoff between CB40 thread and main thread */
static int      g_want_pmt = 0;
static uint16_t g_want_es_pids[MAX_ES_PIDS];
static int      g_want_es_count = 0;
static uint8_t  g_pmt_pidx_found = 0xFF;
static uint16_t g_pmt_pid_found = 0;
static uint8_t  g_pmt_buf[4096];
static size_t   g_pmt_len = 0;
static int      g_pmt_ready = 0;
static int      g_capmt_sent = 0;

/* Track bound key indices for CA_SET_PID so CW writes can re-assert descrambler if needed */
static int32_t  g_pid_key_map_pid[MAX_ES_PIDS];
static int32_t  g_pid_key_map_idx[MAX_ES_PIDS];
static int      g_pid_key_map_cnt = 0;

static void log_rotate_if_needed(void) {
    if (!g_log_path || !g_log_fp) return;
    long pos = ftell(g_log_fp);
    if (pos < 0 || (size_t)pos < g_max_log_bytes) return;
    fclose(g_log_fp);
    g_log_fp = NULL;
    char prev_path[512];
    snprintf(prev_path, sizeof(prev_path), "%s.prev", g_log_path);
    (void)rename(g_log_path, prev_path);
    g_log_fp = fopen(g_log_path, "a");
}

static void log_open(const char* path, size_t max_kb) {
    if (max_kb >= 16 && max_kb <= 8192) g_max_log_bytes = max_kb * 1024;
    if (!path || !path[0]) { g_log_path = NULL; g_log_fp = NULL; return; }
    g_log_path = path;
    g_log_fp = fopen(path, "a");
    if (g_log_fp) log_rotate_if_needed();
}

static void log_close(void) {
    pthread_mutex_lock(&g_log_lock);
    if (g_log_fp) { fclose(g_log_fp); g_log_fp = NULL; }
    pthread_mutex_unlock(&g_log_lock);
}

static void log_msg(const char* lvl, const char* fmt, ...) {
    pthread_mutex_lock(&g_log_lock);
    log_rotate_if_needed();
    FILE* out = g_log_fp ? g_log_fp : stdout;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm_now;
    localtime_r(&ts.tv_sec, &tm_now);
    fprintf(out, "[%02d:%02d:%02d.%03ld] [%s] ",
            tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, ts.tv_nsec / 1000000L, lvl);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
    fprintf(out, "\n");
    fflush(out);
    pthread_mutex_unlock(&g_log_lock);
}

#define LOGI(...) log_msg("INFO", __VA_ARGS__)
#define LOGW(...) log_msg("WARN", __VA_ARGS__)
#define LOGE(...) log_msg("ERR ", __VA_ARGS__)
#define LOGD(...) do { if (g_verbose) log_msg("DBG ", __VA_ARGS__); } while (0)

static void handle_sig(int sig) { (void)sig; g_running = 0; }

static uint16_t rd_be16(const uint8_t* p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t rd_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}
static void wr_be16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF); }
static void wr_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xFF);
}

static int send_all_locked(int fd, const void* buf, size_t len) {
    if (fd < 0) return -1;
    const uint8_t* p = (const uint8_t*)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int dvbapi_send_packet(const void* buf, size_t len) {
    pthread_mutex_lock(&g_sock_lock);
    int rc = send_all_locked(g_dvbapi_fd, buf, len);
    pthread_mutex_unlock(&g_sock_lock);
    return rc;
}

/* ============================================================
 * Linux-DVB section filter software matcher (bytes 0 + 3..17)
 * ============================================================ */
static int dvb_filter_match(const ActiveFilter* af, const uint8_t* sec, size_t len) {
    if (len < 3) return 0;
    /* Byte 0 = table_id */
    if (af->mask[0]) {
        uint8_t diff = (uint8_t)((sec[0] ^ af->filter[0]) & af->mask[0]);
        uint8_t pos_mask = (uint8_t)(af->mask[0] & ~af->mode[0]);
        if (diff & pos_mask) return 0;
    }
    /* Bytes 1..15 in Linux DVB dmx_filter map to section[3..17] (skipping 2-byte section_length) */
    int has_neg = 0, neg_matched = 0;
    for (int i = 1; i < 16; ++i) {
        if (!af->mask[i]) continue;
        size_t sidx = (size_t)(i + 2);
        if (sidx >= len) return 0;
        uint8_t diff = (uint8_t)((sec[sidx] ^ af->filter[i]) & af->mask[i]);
        uint8_t pos_m = (uint8_t)(af->mask[i] & ~af->mode[i]);
        uint8_t neg_m = (uint8_t)(af->mask[i] &  af->mode[i]);
        if (diff & pos_m) return 0;
        if (neg_m) {
            has_neg = 1;
            if (diff & neg_m) neg_matched = 1;
        }
    }
    if (has_neg && !neg_matched) return 0;
    return 1;
}

/* ============================================================
 * PMT matcher: verify PMT belongs to active ES PIDs (ignores background SI scans)
 * ============================================================ */
static int pmt_matches_es_pids(const uint8_t* pmt, size_t len,
                               const uint16_t* es_pids, int es_count,
                               int* has_ca_out) {
    if (has_ca_out) *has_ca_out = 0;
    if (!pmt || len < 12 || pmt[0] != 0x02 || es_count <= 0) return 0;
    size_t sec_len = (size_t)(((pmt[1] & 0x0Fu) << 8) | pmt[2]);
    if (3 + sec_len > len || sec_len < 13) return 0;
    size_t pmt_end = 3 + sec_len - 4; /* exclude CRC32 */
    uint16_t pi_len = (uint16_t)(((pmt[10] & 0x0Fu) << 8) | pmt[11]);
    size_t p = 12;
    size_t pi_end = p + pi_len;
    if (pi_end > pmt_end) return 0;

    int has_ca = 0;
    while (p + 2 <= pi_end) {
        uint8_t tag = pmt[p], dlen = pmt[p + 1];
        if (p + 2 + dlen > pi_end) break;
        if (tag == 0x09) has_ca = 1;
        p += (size_t)(2 + dlen);
    }

    int matched = 0;
    p = pi_end;
    while (p + 5 <= pmt_end) {
        uint16_t epid    = (uint16_t)(((pmt[p + 1] & 0x1Fu) << 8) | pmt[p + 2]);
        uint16_t es_ilen = (uint16_t)(((pmt[p + 3] & 0x0Fu) << 8) | pmt[p + 4]);
        if (p + 5 + es_ilen > pmt_end) break;

        for (int i = 0; i < es_count; ++i) {
            if (es_pids[i] == epid) { matched = 1; break; }
        }

        size_t q = p + 5, q_end = p + 5 + es_ilen;
        while (q + 2 <= q_end) {
            uint8_t tag = pmt[q], dlen = pmt[q + 1];
            if (q + 2 + dlen > q_end) break;
            if (tag == 0x09) has_ca = 1;
            q += (size_t)(2 + dlen);
        }
        p = q_end;
    }

    if (has_ca_out) *has_ca_out = has_ca;
    return matched;
}

/* ============================================================
 * MTAL CB40 callback (runs on /dev/cb thread)
 * ============================================================ */
static void mtal_cb40_handler(const uint8_t* ev) {
    if (!ev || !g_running) return;
    uint8_t code = ev[0];
    uint8_t pidx = ev[1];
    if (code != 0) return; /* only PSI/ECM section notifications */

    uint32_t serial = *(const uint32_t*)(ev + 8);
    uint64_t secAddr = (uint64_t)(*(const uint32_t*)(ev + 0x10)) |
                       ((uint64_t)(*(const uint32_t*)(ev + 0x14)) << 32);
    uint64_t secLen  = (uint64_t)(*(const uint32_t*)(ev + 0x18)) |
                       ((uint64_t)(*(const uint32_t*)(ev + 0x1c)) << 32);
    if (secLen < 3 || secLen > 4096) return;

    /* 1. Check whether this pidx belongs to one of our own ECM filters, or if we are snooping PMT */
    int want_pmt = 0;
    uint16_t want_es[MAX_ES_PIDS];
    int want_es_cnt = 0;
    int flt_idx = -1;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_FILTERS; ++i) {
        if (g_filters[i].active && g_filters[i].mtal_pidx == pidx) {
            flt_idx = i;
            break;
        }
    }
    if (flt_idx < 0 && g_want_pmt && !g_pmt_ready && g_want_es_count > 0) {
        want_pmt = 1;
        want_es_cnt = g_want_es_count;
        memcpy(want_es, g_want_es_pids, (size_t)want_es_cnt * sizeof(uint16_t));
    }
    pthread_mutex_unlock(&g_lock);

    if (flt_idx < 0) {
        /* Read-only snoop on dtv_svc PSI slots: NEVER unlock dtv_svc's buffer! */
        if (want_pmt && g_mtal.psi_get_buf) {
            uint8_t tmp[4096];
            memset(tmp, 0, (size_t)secLen);
            if (g_mtal.psi_get_buf(pidx, (uint8_t)serial, secAddr, 0, secLen, tmp) == 0 &&
                tmp[0] == 0x02 &&
                pmt_matches_es_pids(tmp, (size_t)secLen, want_es, want_es_cnt, NULL)) {
                uint16_t found_pid = 0;
                if (g_mtal.get_pid) {
                    uint8_t praw[128];
                    memset(praw, 0, sizeof(praw));
                    if (g_mtal.get_pid(pidx, 0x00000007u, praw) == 0) {
                        found_pid = (uint16_t)(praw[2] | ((uint16_t)praw[3] << 8));
                    }
                }
                pthread_mutex_lock(&g_lock);
                if (g_want_pmt && !g_pmt_ready) {
                    memcpy(g_pmt_buf, tmp, (size_t)secLen);
                    g_pmt_len = (size_t)secLen;
                    g_pmt_pidx_found = pidx;
                    g_pmt_pid_found = found_pid;
                    g_pmt_ready = 1;
                    g_want_pmt = 0;
                }
                pthread_mutex_unlock(&g_lock);
            }
        }
        return;
    }

    if (!g_mtal.psi_get_buf || !g_mtal.psi_unlock_buf) return;

    /* 2. Our own ECM/EMM filter slot: read AND unlock ring buffer */
    uint8_t sec[4096];
    int rc = g_mtal.psi_get_buf(pidx, (uint8_t)serial, secAddr, 0, secLen, sec);
    (void)g_mtal.psi_unlock_buf(pidx, (uint8_t)serial, secLen, secAddr);
    if (rc != 0) return;

    /* Compute exact DVB section length from header */
    size_t dvb_len = (size_t)(((sec[1] & 0x0Fu) << 8) | sec[2]) + 3;
    if (dvb_len > (size_t)secLen || dvb_len < 3) dvb_len = (size_t)secLen;

    uint8_t send_pkt[4104];
    size_t  send_len = 0;

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_FILTERS; ++i) {
        ActiveFilter* af = &g_filters[i];
        if (!af->active || af->mtal_pidx != pidx) continue;
        if (!dvb_filter_match(af, sec, dvb_len)) continue;

        /* Skip identical repeated ECM/EMM sections so OSCam isn't flooded every 100ms */
        if (dvb_len <= sizeof(af->last_sec) &&
            af->last_sec_len == dvb_len &&
            memcmp(af->last_sec, sec, dvb_len) == 0) {
            continue;
        }
        if (dvb_len <= sizeof(af->last_sec)) {
            memcpy(af->last_sec, sec, dvb_len);
            af->last_sec_len = dvb_len;
        }

        wr_be32(send_pkt, DVBAPI_FILTER_DATA);
        send_pkt[4] = af->demux_id;
        send_pkt[5] = af->filter_num;
        memcpy(send_pkt + 6, sec, dvb_len);
        send_len = 6 + dvb_len;

        LOGD("TX FILTER_DATA: demux=%u flt=%u pid=0x%04x tbl=0x%02x len=%zu",
             af->demux_id, af->filter_num, af->pid, sec[0], dvb_len);
        break;
    }
    pthread_mutex_unlock(&g_lock);

    if (send_len > 0) {
        (void)dvbapi_send_packet(send_pkt, send_len);
    }
}

/* ============================================================
 * EN 50221 CA_PMT builder
 * ============================================================ */
static int build_capmt_from_pmt(const uint8_t* pmt, size_t pmt_len,
                                uint8_t adapter_idx, uint8_t demux_idx,
                                uint16_t pmt_pid,
                                uint8_t* out, size_t out_cap) {
    if (!pmt || pmt_len < 16 || pmt[0] != 0x02) return -1;

    uint16_t sec_len = (uint16_t)(((pmt[1] & 0x0Fu) << 8) | pmt[2]);
    size_t total_sec = (size_t)sec_len + 3;
    if (total_sec > pmt_len || total_sec < 16) return -1;
    size_t pmt_end = total_sec - 4;

    uint16_t prog_num      = rd_be16(pmt + 3);
    uint8_t  ver_byte      = pmt[5];
    uint16_t prog_info_len = (uint16_t)(((pmt[10] & 0x0Fu) << 8) | pmt[11]);
    if (12 + prog_info_len > pmt_end) return -1;

    uint8_t body[2048];
    size_t bpos = 0;

    body[bpos++] = CA_PMT_LIST_ONLY;
    wr_be16(body + bpos, prog_num); bpos += 2;
    body[bpos++] = ver_byte;

    size_t pi_len_off = bpos;
    bpos += 2;

    body[bpos++] = CA_PMT_CMD_OK_DESCRAMBLING;
    body[bpos++] = 0x83; body[bpos++] = 0x01; body[bpos++] = adapter_idx;
    body[bpos++] = 0x86; body[bpos++] = 0x01; body[bpos++] = demux_idx;
    body[bpos++] = 0x87; body[bpos++] = 0x01; body[bpos++] = adapter_idx;
    body[bpos++] = 0x84; body[bpos++] = 0x02; wr_be16(body + bpos, pmt_pid); bpos += 2;

    size_t p = 12;
    size_t pi_end = 12 + prog_info_len;
    while (p + 2 <= pi_end) {
        uint8_t tag = pmt[p];
        uint8_t dlen = pmt[p + 1];
        if (p + 2 + dlen > pi_end) break;
        if (tag == 0x09 && bpos + 2 + dlen < sizeof(body) - 32) {
            memcpy(body + bpos, pmt + p, (size_t)(2 + dlen));
            bpos += (size_t)(2 + dlen);
        }
        p += (size_t)(2 + dlen);
    }

    uint16_t out_pi_len = (uint16_t)(bpos - (pi_len_off + 2));
    body[pi_len_off]     = (uint8_t)((out_pi_len >> 8) & 0x0F);
    body[pi_len_off + 1] = (uint8_t)(out_pi_len & 0xFF);

    p = pi_end;
    while (p + 5 <= pmt_end) {
        uint8_t  stype   = pmt[p];
        uint16_t epid    = (uint16_t)(((pmt[p + 1] & 0x1Fu) << 8) | pmt[p + 2]);
        uint16_t es_ilen = (uint16_t)(((pmt[p + 3] & 0x0Fu) << 8) | pmt[p + 4]);
        if (p + 5 + es_ilen > pmt_end) break;

        if (bpos + 6 >= sizeof(body)) break;
        body[bpos++] = stype;
        wr_be16(body + bpos, epid); bpos += 2;
        size_t es_len_off = bpos;
        bpos += 2;

        size_t q = p + 5;
        size_t q_end = p + 5 + es_ilen;
        int has_ca = 0;
        while (q + 2 <= q_end) {
            uint8_t tag = pmt[q];
            uint8_t dlen = pmt[q + 1];
            if (q + 2 + dlen > q_end) break;
            if (tag == 0x09) {
                if (!has_ca && bpos + 1 < sizeof(body)) {
                    body[bpos++] = CA_PMT_CMD_OK_DESCRAMBLING;
                    has_ca = 1;
                }
                if (bpos + 2 + dlen < sizeof(body)) {
                    memcpy(body + bpos, pmt + q, (size_t)(2 + dlen));
                    bpos += (size_t)(2 + dlen);
                }
            }
            q += (size_t)(2 + dlen);
        }

        uint16_t out_es_len = (uint16_t)(bpos - (es_len_off + 2));
        body[es_len_off]     = (uint8_t)((out_es_len >> 8) & 0x0F);
        body[es_len_off + 1] = (uint8_t)(out_es_len & 0xFF);
        p = q_end;
    }

    size_t hdr_len = (bpos < 128) ? 4 : ((bpos < 256) ? 5 : 6);
    if (hdr_len + bpos > out_cap) return -1;

    size_t o = 0;
    out[o++] = 0x9F;
    out[o++] = 0x80;
    out[o++] = 0x32;
    if (bpos < 128) {
        out[o++] = (uint8_t)bpos;
    } else if (bpos < 256) {
        out[o++] = 0x81;
        out[o++] = (uint8_t)bpos;
    } else {
        out[o++] = 0x82;
        wr_be16(out + o, (uint16_t)bpos);
        o += 2;
    }
    memcpy(out + o, body, bpos);
    return (int)(o + bpos);
}

/* ============================================================
 * MTAL initialization, filter management & CW programming
 * ============================================================ */
static int mtal_load(int enable_cb) {
    memset(&g_mtal, 0, sizeof(g_mtal));
    g_mtal.lib = dlopen("/system/vendor/lib/libmtal.so", RTLD_NOW);
    if (!g_mtal.lib) {
        LOGE("dlopen(/system/vendor/lib/libmtal.so) failed: %s", dlerror());
        return -1;
    }

    g_mtal.open_mtal         = dlsym(g_mtal.lib, "OpenMtalDeviceHandle");
    g_mtal.close_mtal        = dlsym(g_mtal.lib, "CloseMtalDeviceHandle");
    g_mtal.get_fd            = dlsym(g_mtal.lib, "_DRV_GetMtalDeviceHandle");
    g_mtal.cb_init           = dlsym(g_mtal.lib, "CB_InitLib");
    g_mtal.cb_reg            = dlsym(g_mtal.lib, "CB_RegCbFunc");
    g_mtal.cb_unreg          = dlsym(g_mtal.lib, "CB_UnregCbFunc");
    g_mtal.conn_info         = dlsym(g_mtal.lib, "MTDMX_ConnectInfo");
    g_mtal.disc_info         = dlsym(g_mtal.lib, "MTDMX_DisconnectInfo");
    g_mtal.conn_flt          = dlsym(g_mtal.lib, "MTDMX_ConnectFilter");
    g_mtal.disc_flt          = dlsym(g_mtal.lib, "MTDMX_DisconnectFilter");
    g_mtal.get_pid           = dlsym(g_mtal.lib, "MTDMX_GetPid");
    g_mtal.set_pid           = dlsym(g_mtal.lib, "MTDMX_SetPid");
    g_mtal.free_pid          = dlsym(g_mtal.lib, "MTDMX_FreePid");
    g_mtal.set_gen_flt       = dlsym(g_mtal.lib, "MTDMX_SetGenericFilter");
    g_mtal.get_scramble      = dlsym(g_mtal.lib, "MTDMX_GetScrambleState");
    g_mtal.get_raw_scramble  = dlsym(g_mtal.lib, "MTDMX_GetRawScrambleState");
    g_mtal.get_counters      = dlsym(g_mtal.lib, "MTDMX_GetPidCounters");
    g_mtal.get_pkt_status    = dlsym(g_mtal.lib, "MTDMX_GetPacketStatus");
    g_mtal.set_dvb_key       = dlsym(g_mtal.lib, "MTDMX_SetDVBKey");
    g_mtal.set_descrambl_pid = dlsym(g_mtal.lib, "MTDMX_SetDescramblPid");
    g_mtal.psi_get_buf       = dlsym(g_mtal.lib, "MTDMX_PSI_GetBuffer");
    g_mtal.psi_unlock_buf    = dlsym(g_mtal.lib, "MTDMX_PSI_UnlockBuffer");

    if (!g_mtal.open_mtal || !g_mtal.get_pid || !g_mtal.set_dvb_key || !g_mtal.set_descrambl_pid) {
        LOGE("Required MTDMX symbols missing in libmtal.so");
        return -1;
    }

    int rc = g_mtal.open_mtal();
    int fd = g_mtal.get_fd ? g_mtal.get_fd() : -1;
    if (fd < 0) {
        LOGE("OpenMtalDeviceHandle failed (rc=%d, fd=%d)", rc, fd);
        return -1;
    }

    if (enable_cb && g_mtal.cb_init && g_mtal.cb_reg) {
        if (g_mtal.cb_init() == 0) {
            g_mtal.cb_reg(40, 0, (void*)mtal_cb40_handler);
            LOGI("MTAL + CB40 initialized (/dev/mtal fd=%d)", fd);
        } else {
            LOGW("CB_InitLib failed — PSI section capture unavailable");
        }
    } else {
        LOGI("MTAL initialized (/dev/mtal fd=%d)", fd);
    }
    return 0;
}

static void mtal_close_filter_slot_locked(ActiveFilter* af) {
    if (!af->active) return;
    MtdmxPid mp;
    memset(&mp, 0, sizeof(mp));
    mp.fgEnable = 0;
    if (g_mtal.set_pid) g_mtal.set_pid(af->mtal_pidx, 0x01u, &mp);

    MtdmxGenFilter gf;
    memset(&gf, 0, sizeof(gf));
    gf.fgEnable = 0;
    if (g_mtal.set_gen_flt) g_mtal.set_gen_flt(af->mtal_fidx, 0x01u, &gf);
    if (g_mtal.disc_flt) g_mtal.disc_flt(af->mtal_fidx);
    if (g_mtal.free_pid) g_mtal.free_pid(af->mtal_pidx);
    if (g_mtal.disc_info) g_mtal.disc_info(af->mtal_pidx);

    af->active = 0;
}

static void mtal_release_all_filters(void) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_FILTERS; ++i) {
        mtal_close_filter_slot_locked(&g_filters[i]);
    }
    g_pid_key_map_cnt = 0;
    pthread_mutex_unlock(&g_lock);
}

static void mtal_unload(void) {
    mtal_release_all_filters();
    if (g_mtal.cb_unreg) g_mtal.cb_unreg(40, (void*)mtal_cb40_handler);
    if (g_mtal.close_mtal) g_mtal.close_mtal();
    /* Note: do not call CB_UninitLib() — its pthread_join blocks on /dev/cb ioctl */
}

static void mtal_dump_live_pids(void) {
    printf("=== MTAL TS Packet Status (200ms) ===\n");
    if (g_mtal.get_pkt_status) {
        for (uint8_t ts = 0; ts < 6; ++ts) {
            uint32_t rcv = 0, drp = 0;
            int rc = g_mtal.get_pkt_status(ts, 200, &rcv, &drp);
            printf("  TS[%u]: rc=%d rcv=%u drop=%u\n", ts, rc, rcv, drp);
        }
    }
    printf("\n=== MTAL Active PID Table (0..95) ===\n");
    int found = 0;
    for (uint8_t pidx = 0; pidx < MAX_PIDX; ++pidx) {
        uint8_t raw[128];
        memset(raw, 0, sizeof(raw));
        if (g_mtal.get_pid(pidx, 0xFFFFFFE7u, raw) != 0) continue;
        uint8_t en = raw[0];
        uint16_t pid = (uint16_t)(raw[2] | ((uint16_t)raw[3] << 8));
        if (!en && pid == 0) continue;
        uint32_t type = *(uint32_t*)(raw + 0x18);
        uint8_t dev_id = raw[0x2c];
        uint8_t ts_idx = raw[0x2e];
        uint32_t sc = 0xFF, rsc = 0xFF, cnt[8] = {0};
        if (g_mtal.get_scramble) g_mtal.get_scramble(pidx, &sc);
        if (g_mtal.get_raw_scramble) g_mtal.get_raw_scramble(pidx, &rsc);
        if (g_mtal.get_counters) g_mtal.get_counters(pidx, cnt);
        printf("  pidx=%2u en=%u pid=0x%04x(%4u) type=%u dev=%u ts=%u sc=%u rsc=%u cnt=(pes=%u,pic=%u,sec=%u)\n",
               pidx, en, pid, pid, type, dev_id, ts_idx, sc, rsc, cnt[0], cnt[1], cnt[2]);
        found++;
    }
    printf("Total active PID slots: %d\n", found);
}

static int is_our_pidx_locked(uint8_t pidx) {
    for (int i = 0; i < MAX_FILTERS; ++i) {
        if (g_filters[i].active && g_filters[i].mtal_pidx == pidx) return 1;
    }
    return 0;
}

static int is_our_fidx_locked(uint8_t fidx) {
    for (int i = 0; i < MAX_FILTERS; ++i) {
        if (g_filters[i].active && g_filters[i].mtal_fidx == fidx) return 1;
    }
    return 0;
}

/* Allocate a free MTAL pidx slot outside dtv_svc's active slots */
static int alloc_free_pidx_locked(uint8_t* out_pidx) {
    static const uint8_t pool[] = {
        15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
        28, 29, 30, 31, 10, 11, 12, 13, 14
    };
    for (size_t i = 0; i < sizeof(pool); ++i) {
        uint8_t p = pool[i];
        if (is_our_pidx_locked(p)) continue;
        uint8_t raw[128];
        memset(raw, 0, sizeof(raw));
        if (g_mtal.get_pid(p, 0x00000003u, raw) == 0 && raw[0] != 0) continue;
        *out_pidx = p;
        return 0;
    }
    return -1;
}

static int alloc_free_fidx_locked(uint8_t* out_fidx) {
    for (uint8_t f = 30; f < 48; ++f) {
        if (!is_our_fidx_locked(f)) { *out_fidx = f; return 0; }
    }
    for (uint8_t f = 16; f < 30; ++f) {
        if (!is_our_fidx_locked(f)) { *out_fidx = f; return 0; }
    }
    return -1;
}

static void mtal_open_filter(uint8_t demux_id, uint8_t filter_num, uint16_t pid,
                             const uint8_t flt[16], const uint8_t mask[16],
                             const uint8_t mode[16], uint32_t flags) {
    pthread_mutex_lock(&g_lock);

    int slot = -1;
    for (int i = 0; i < MAX_FILTERS; ++i) {
        if (g_filters[i].active &&
            g_filters[i].demux_id == demux_id &&
            g_filters[i].filter_num == filter_num) {
            mtal_close_filter_slot_locked(&g_filters[i]);
            slot = i;
            break;
        }
        if (!g_filters[i].active && slot < 0) slot = i;
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_lock);
        LOGW("DMX_SET_FILTER: filter table full");
        return;
    }

    uint8_t pidx = 0xFF, fidx = 0xFF;
    if (alloc_free_pidx_locked(&pidx) != 0 || alloc_free_fidx_locked(&fidx) != 0) {
        pthread_mutex_unlock(&g_lock);
        LOGW("DMX_SET_FILTER: no free MTAL pidx/fidx for pid=0x%04x", pid);
        return;
    }

    uint8_t ts_idx = g_cur_chan.ts_index;
    MtdmxConnInfo ci = { .u1TsIndex = ts_idx, ._pad = {0}, .eConnType = 0 };
    if (g_mtal.conn_info(pidx, &ci) != 0) {
        pthread_mutex_unlock(&g_lock);
        LOGW("MTDMX_ConnectInfo(pidx=%u, ts=%u) failed", pidx, ts_idx);
        return;
    }
    if (g_mtal.conn_flt(fidx, 1) != 0) {
        g_mtal.disc_info(pidx);
        pthread_mutex_unlock(&g_lock);
        LOGW("MTDMX_ConnectFilter(fidx=%u) failed", fidx);
        return;
    }

    MtdmxPid mp;
    memset(&mp, 0, sizeof(mp));
    mp.fgAllocateBuffer = 1;
    mp.u4BufAddr        = 0;
    mp.u4BufSize        = 0x4000;
    mp.ePidType         = 1; /* PSI */
    mp.u1TsIndex        = ts_idx;

    int ok = (g_mtal.set_pid(pidx, 0x04u, &mp) == 0);
    mp.u2Pid = pid;
    if (ok) ok = (g_mtal.set_pid(pidx, 0x02u, &mp) == 0);
    mp.pfnNotify = 1;
    if (ok) ok = (g_mtal.set_pid(pidx, 0x08u, &mp) == 0);

    MtdmxGenFilter gf;
    memset(&gf, 0, sizeof(gf));
    gf.fgEnable   = 1;
    gf.fgCheckCrc = (flags & DMX_CHECK_CRC) ? 1 : 0;
    gf.eMode      = 0;
    gf.u1Pidx     = pidx;
    gf.u1Offset   = 0;
    /* Hardware matches byte 0 (table_id); remaining bytes [1..15] matched in software */
    gf.au1Data[0] = flt[0];
    gf.au1Mask[0] = mask[0];
    if (ok) ok = (g_mtal.set_gen_flt(fidx, 0x3Fu, &gf) == 0);

    ActiveFilter* af = &g_filters[slot];
    if (ok) {
        memset(af, 0, sizeof(*af));
        af->active     = 1;
        af->demux_id   = demux_id;
        af->filter_num = filter_num;
        af->pid        = pid;
        af->flags      = flags;
        af->mtal_pidx  = pidx;
        af->mtal_fidx  = fidx;
        memcpy(af->filter, flt, 16);
        memcpy(af->mask, mask, 16);
        memcpy(af->mode, mode, 16);

        mp.fgEnable = 1;
        ok = (g_mtal.set_pid(pidx, 0x01u, &mp) == 0);
        if (!ok) {
            mtal_close_filter_slot_locked(af);
        }
    } else {
        g_mtal.disc_flt(fidx);
        g_mtal.free_pid(pidx);
        g_mtal.disc_info(pidx);
    }

    pthread_mutex_unlock(&g_lock);

    if (ok) {
        LOGI("DMX_SET_FILTER OK: demux=%u flt=%u pid=0x%04x tbl=%02x/%02x -> pidx=%u fidx=%u",
             demux_id, filter_num, pid, flt[0], mask[0], pidx, fidx);
    } else {
        LOGW("DMX_SET_FILTER FAILED: demux=%u flt=%u pid=0x%04x", demux_id, filter_num, pid);
    }
}

static void mtal_stop_filter(uint8_t demux_id, uint8_t filter_num, uint16_t pid) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_FILTERS; ++i) {
        if (g_filters[i].active &&
            g_filters[i].demux_id == demux_id &&
            g_filters[i].filter_num == filter_num) {
            uint8_t p = g_filters[i].mtal_pidx, f = g_filters[i].mtal_fidx;
            mtal_close_filter_slot_locked(&g_filters[i]);
            pthread_mutex_unlock(&g_lock);
            LOGI("DMX_STOP: demux=%u flt=%u pid=0x%04x (freed pidx=%u fidx=%u)",
                 demux_id, filter_num, pid, p, f);
            return;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

static int g_cw_mode    = 1; /* 0=raw, 1=rev32, 2=raw+inv, 3=rev32+inv, 4=rev64, 5=rev64+inv, 6=swap32, 7=swap32+inv */
static int g_desc_mode  = MTDMX_DESC_MODE_DVB;
static int g_key_offset = 0;

static void mtal_apply_ca_pid(uint16_t pid, int32_t key_index) {
    if (!g_mtal.get_pid || !g_mtal.set_descrambl_pid) return;

    /* Record mapping */
    pthread_mutex_lock(&g_lock);
    int found_m = 0;
    for (int i = 0; i < g_pid_key_map_cnt; ++i) {
        if (g_pid_key_map_pid[i] == (int32_t)pid) {
            g_pid_key_map_idx[i] = key_index;
            found_m = 1;
            break;
        }
    }
    if (!found_m && g_pid_key_map_cnt < MAX_ES_PIDS) {
        g_pid_key_map_pid[g_pid_key_map_cnt] = (int32_t)pid;
        g_pid_key_map_idx[g_pid_key_map_cnt] = key_index;
        g_pid_key_map_cnt++;
    }
    pthread_mutex_unlock(&g_lock);

    int matched = 0;
    for (uint8_t pidx = 0; pidx < MAX_PIDX; ++pidx) {
        uint8_t raw[128];
        memset(raw, 0, sizeof(raw));
        if (g_mtal.get_pid(pidx, 0x00000007u, raw) != 0) continue;
        uint8_t en = raw[0];
        uint16_t cur_pid = (uint16_t)(raw[2] | ((uint16_t)raw[3] << 8));
        uint32_t ptype = *(uint32_t*)(raw + 0x18);
        if (!en || cur_pid != pid || ptype == 0 || ptype == 1) continue; /* skip PCR & PSI */

        int desc_mode = (key_index >= 0 && key_index < 8) ? g_desc_mode : MTDMX_DESC_MODE_NONE;
        uint8_t kidx  = (key_index >= 0 && key_index < 8) ? (uint8_t)((key_index + g_key_offset) & 7) : 0;
        int rc = g_mtal.set_descrambl_pid(pidx, desc_mode, kidx);
        LOGI("CA_SET_PID: pid=0x%04x -> pidx=%u(type=%u) mode=%d keyIdx=%u (rc=%d)",
             pid, pidx, ptype, desc_mode, kidx, rc);
        matched++;
    }
    if (!matched) {
        LOGD("CA_SET_PID: pid=0x%04x not found in active MTAL ES PIDs", pid);
    }
}

static void mtal_apply_cw(uint32_t index, uint32_t parity, const uint8_t cw[8]) {
    if (!g_mtal.set_dvb_key) return;
    if (index >= 8) return;

    uint8_t kidx = (uint8_t)((index + (uint32_t)g_key_offset) & 7u);
    int inv_parity = (g_cw_mode & 2) ? 1 : 0;
    int fgEven = inv_parity ? ((parity == 0) ? 0 : 1) : ((parity == 0) ? 1 : 0);

    uint8_t k[8];
    int perm = (g_cw_mode >> 2) * 2 + (g_cw_mode & 1);
    if (perm == 1) {
        /* rev32: swap bytes inside each 32-bit word (matches libmtal.so rev) */
        k[0] = cw[3]; k[1] = cw[2]; k[2] = cw[1]; k[3] = cw[0];
        k[4] = cw[7]; k[5] = cw[6]; k[6] = cw[5]; k[7] = cw[4];
    } else if (perm == 2) {
        /* rev64: full 8-byte reverse */
        for (int i = 0; i < 8; ++i) k[i] = cw[7 - i];
    } else if (perm == 3) {
        /* swap32: swap 32-bit halves */
        memcpy(k, cw + 4, 4);
        memcpy(k + 4, cw, 4);
    } else {
        /* raw */
        memcpy(k, cw, 8);
    }

    int rc = g_mtal.set_dvb_key(kidx, fgEven, k);
    LOGI("CA_SET_DESCR: rc=%d", rc);

    /* Ensure all currently scrambled ES PIDs for this channel are bound to keyIdx */
    if (g_pid_key_map_cnt == 0 && g_cur_chan.active) {
        for (int i = 0; i < g_cur_chan.es_count; ++i) {
            int r2 = g_mtal.set_descrambl_pid(g_cur_chan.es_pidxs[i], g_desc_mode, kidx);
            LOGI("  Auto-bound ES pid=0x%04x (pidx=%u) -> descMode=%d keyIdx=%u (rc=%d)",
                 g_cur_chan.es_pids[i], g_cur_chan.es_pidxs[i], g_desc_mode, kidx, r2);
        }
    }
}

/* ============================================================
 * OSCam dvbapi TCP client (protocol v2)
 * ============================================================ */
static int recv_exact(int fd, void* buf, size_t len, int timeout_ms) {
    uint8_t* p = (uint8_t*)buf;
    size_t got = 0;
    while (got < len) {
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, timeout_ms);
        if (pr == 0) return -2;
        if (pr < 0) { if (errno == EINTR) continue; return -1; }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
        ssize_t n = recv(fd, p + got, len - got, 0);
        if (n == 0) return -1;
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        got += (size_t)n;
    }
    return 0;
}

static int dvbapi_connect(const char* host, uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) { close(fd); return -1; }
    if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) { close(fd); return -1; }

    const char* name = "mtal_dvbapi_bridge (Philips TPM171E MT5891)";
    uint8_t nlen = (uint8_t)strlen(name);
    uint8_t pkt[128];
    wr_be32(pkt, DVBAPI_CLIENT_INFO);
    wr_be16(pkt + 4, DVBAPI_PROTO_VER);
    pkt[6] = nlen;
    memcpy(pkt + 7, name, nlen);

    if (send_all_locked(fd, pkt, 7 + nlen) < 0) { close(fd); return -1; }

    uint8_t hdr[7];
    if (recv_exact(fd, hdr, 7, 3000) != 0) { close(fd); return -1; }
    uint32_t op   = rd_be32(hdr);
    uint16_t sver = rd_be16(hdr + 4);
    uint8_t  slen = hdr[6];
    char sinfo[256];
    memset(sinfo, 0, sizeof(sinfo));
    if (slen > 0 && recv_exact(fd, sinfo, slen, 2000) != 0) { close(fd); return -1; }
    if (op != DVBAPI_SERVER_INFO) { close(fd); return -1; }

    LOGI("Connected to OSCam dvbapi %s:%u — server proto v%u: \"%s\"", host, port, sver, sinfo);
    return fd;
}

static void dvbapi_send_stop(void) {
    uint8_t stop_pkt[8] = { 0x9F, 0x80, 0x3F, 0x04, 0x83, 0x02, 0x00, 0xFF };
    (void)dvbapi_send_packet(stop_pkt, sizeof(stop_pkt));
    LOGI("Sent DVBAPI_AOT_CA_STOP to OSCam");
}

static int dvbapi_handle_incoming(int fd) {
    uint8_t op_buf[4];
    int r = recv_exact(fd, op_buf, 4, 100);
    if (r == -2) return 0;
    if (r < 0) return -1;

    uint32_t opcode = rd_be32(op_buf);
    uint8_t adapter = 0;
    if (opcode != DVBAPI_SERVER_INFO) {
        if (recv_exact(fd, &adapter, 1, 1000) != 0) return -1;
    }

    switch (opcode) {
        case DVBAPI_CA_SET_PID: {
            uint8_t body[8];
            if (recv_exact(fd, body, sizeof(body), 1000) != 0) return -1;
            mtal_apply_ca_pid((uint16_t)rd_be32(body), (int32_t)rd_be32(body + 4));
            break;
        }
        case DVBAPI_CA_SET_DESCR: {
            uint8_t body[16];
            if (recv_exact(fd, body, sizeof(body), 1000) != 0) return -1;
            mtal_apply_cw(rd_be32(body), rd_be32(body + 4), body + 8);
            break;
        }
        case DVBAPI_CA_SET_DESCR_MODE: {
            uint8_t body[12];
            if (recv_exact(fd, body, sizeof(body), 1000) != 0) return -1;
            LOGD("CA_SET_DESCR_MODE: idx=%u algo=%u mode=%u",
                 rd_be32(body), rd_be32(body + 4), rd_be32(body + 8));
            break;
        }
        case DVBAPI_CA_SET_DESCR_DATA: {
            uint8_t hdr[16];
            if (recv_exact(fd, hdr, sizeof(hdr), 1000) != 0) return -1;
            uint32_t idx = rd_be32(hdr), parity = rd_be32(hdr + 4);
            uint32_t dtype = rd_be32(hdr + 8), dlen = rd_be32(hdr + 12);
            if (dlen > 256) return -1;
            uint8_t data[256];
            if (dlen > 0 && recv_exact(fd, data, dlen, 1000) != 0) return -1;
            if (dtype == 0 && dlen == 8) mtal_apply_cw(idx, parity, data);
            break;
        }
        case DVBAPI_DMX_SET_FILTER: {
            uint8_t body[60];
            if (recv_exact(fd, body, sizeof(body), 1000) != 0) return -1;
            mtal_open_filter(body[0], body[1], rd_be16(body + 2),
                             body + 4, body + 20, body + 36, rd_be32(body + 56));
            break;
        }
        case DVBAPI_DMX_STOP: {
            uint8_t body[4];
            if (recv_exact(fd, body, sizeof(body), 1000) != 0) return -1;
            mtal_stop_filter(body[0], body[1], rd_be16(body + 2));
            break;
        }
        case DVBAPI_ECM_INFO: {
            uint8_t hdr[14];
            if (recv_exact(fd, hdr, sizeof(hdr), 1000) != 0) return -1;
            uint16_t sid = rd_be16(hdr), caid = rd_be16(hdr + 2), pid = rd_be16(hdr + 4);
            uint32_t ecmtime = rd_be32(hdr + 10);
            /* Consume the metadata but never persist reader/source identifiers. */
            for (int s = 0; s < 4; ++s) {
                uint8_t sl = 0;
                if (recv_exact(fd, &sl, 1, 1000) != 0) return -1;
                uint8_t tmp[256];
                if (sl > 0 && recv_exact(fd, tmp, sl, 1000) != 0) return -1;
            }
            uint8_t hops = 0;
            if (recv_exact(fd, &hops, 1, 1000) != 0) return -1;
            LOGI("ECM_INFO: sid=0x%04x caid=%04x pid=0x%04x time=%ums hops=%u",
                 sid, caid, pid, ecmtime, hops);
            break;
        }
        default:
            LOGW("Unknown OSCam dvbapi opcode 0x%08x — reconnecting", opcode);
            return -1;
    }
    return 1;
}

/* ============================================================
 * Live channel scanner + PMT -> CAPMT injector
 * ============================================================ */
static void hot_bind_es_pid(uint16_t pid, uint8_t pidx) {
    if (!g_mtal.set_descrambl_pid) return;
    int32_t key_index = -1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_pid_key_map_cnt; ++i) {
        if (g_pid_key_map_pid[i] == (int32_t)pid && g_pid_key_map_idx[i] >= 0) {
            key_index = g_pid_key_map_idx[i];
            break;
        }
    }
    if (key_index < 0) {
        for (int i = 0; i < g_pid_key_map_cnt; ++i) {
            if (g_pid_key_map_idx[i] >= 0) {
                key_index = g_pid_key_map_idx[i];
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);

    if (key_index >= 0 && key_index < 8) {
        uint8_t kidx = (uint8_t)((key_index + g_key_offset) & 7);
        int rc = g_mtal.set_descrambl_pid(pidx, g_desc_mode, kidx);
        LOGI("Hot-bound ES pid=0x%04x (pidx=%u) -> mode=%d keyIdx=%u (rc=%d) [no CA_STOP]",
             pid, pidx, g_desc_mode, kidx, rc);
    }
}

static void scan_live_channel(void) {
    if (!g_mtal.get_pid) return;

    static time_t s_sc_stuck_since = 0;
    static time_t s_last_heal = 0;

    ChannelState st;
    memset(&st, 0, sizeof(st));
    st.pmt_pidx = 0xFF;

    int raw_scrambled_es = 0;
    int post_scrambled_es = 0;

    pthread_mutex_lock(&g_lock);
    for (uint8_t pidx = 0; pidx < MAX_PIDX; ++pidx) {
        if (is_our_pidx_locked(pidx)) continue;
        uint8_t raw[128];
        memset(raw, 0, sizeof(raw));
        if (g_mtal.get_pid(pidx, 0x00000007u, raw) != 0) continue;
        uint8_t  en    = raw[0];
        uint16_t pid   = (uint16_t)(raw[2] | ((uint16_t)raw[3] << 8));
        uint32_t ptype = *(uint32_t*)(raw + 0x18);
        if (!en || pid == 0 || pid == 0x1FFF) continue;

        if ((ptype == 4 || ptype == 5) && st.es_count < MAX_ES_PIDS) {
            /* Video (4) or Audio (5) ES PID — true channel identity */
            uint32_t rsc = 0, sc = 0;
            if (g_mtal.get_raw_scramble) g_mtal.get_raw_scramble(pidx, &rsc);
            if (g_mtal.get_scramble)     g_mtal.get_scramble(pidx, &sc);
            if (rsc == 1 || sc == 1) raw_scrambled_es++;
            if (sc == 1) post_scrambled_es++;
            if (st.es_count == 0) st.ts_index = raw[0x2e];
            st.es_pids[st.es_count]  = pid;
            st.es_pidxs[st.es_count] = pidx;
            st.es_count++;
        }
    }
    pthread_mutex_unlock(&g_lock);

    st.active = (st.es_count > 0) ? 1 : 0;

    /* Check if ES PIDs/pidxs changed, and whether we are still on the SAME channel
     * (e.g. Audio PID opened 3s after Video, or user switched audio track CZ <-> EN) */
    int es_changed = (st.es_count != g_cur_chan.es_count) ||
                     (st.es_count > 0 && memcmp(st.es_pids, g_cur_chan.es_pids,
                                                (size_t)st.es_count * sizeof(uint16_t)) != 0) ||
                     (st.es_count > 0 && memcmp(st.es_pidxs, g_cur_chan.es_pidxs,
                                                (size_t)st.es_count * sizeof(uint8_t)) != 0);
    int same_channel = 0;
    if (st.active && g_cur_chan.active) {
        for (int i = 0; i < st.es_count && !same_channel; ++i) {
            for (int j = 0; j < g_cur_chan.es_count; ++j) {
                if (st.es_pids[i] == g_cur_chan.es_pids[j]) {
                    same_channel = 1;
                    break;
                }
            }
        }
    }

    if (same_channel && es_changed) {
        /* Smooth ES addition / audio track switch on SAME channel: bind new ES without CA_STOP */
        for (int i = 0; i < st.es_count; ++i) {
            int existed = 0;
            for (int j = 0; j < g_cur_chan.es_count; ++j) {
                if (st.es_pids[i] == g_cur_chan.es_pids[j] &&
                    st.es_pidxs[i] == g_cur_chan.es_pidxs[j]) {
                    existed = 1;
                    break;
                }
            }
            if (!existed && g_capmt_sent) {
                hot_bind_es_pid(st.es_pids[i], st.es_pidxs[i]);
            }
        }
        g_cur_chan.es_count = st.es_count;
        memcpy(g_cur_chan.es_pids,  st.es_pids,  sizeof(st.es_pids));
        memcpy(g_cur_chan.es_pidxs, st.es_pidxs, sizeof(st.es_pidxs));
        pthread_mutex_lock(&g_lock);
        g_want_es_count = st.es_count;
        memcpy(g_want_es_pids, st.es_pids, (size_t)st.es_count * sizeof(uint16_t));
        pthread_mutex_unlock(&g_lock);
    } else if (st.active != g_cur_chan.active || (!same_channel && es_changed)) {
        /* Real channel switch or tuner idle / standby */
        s_sc_stuck_since = 0;
        if (g_capmt_sent) {
            mtal_release_all_filters();
            dvbapi_send_stop();
            g_capmt_sent = 0;
        }
        g_cur_chan = st;

        pthread_mutex_lock(&g_lock);
        g_pmt_ready = 0;
        g_pmt_len = 0;
        g_pmt_pidx_found = 0xFF;
        g_pmt_pid_found = 0;
        if (st.active) {
            g_want_es_count = st.es_count;
            memcpy(g_want_es_pids, st.es_pids, (size_t)st.es_count * sizeof(uint16_t));
            g_want_pmt = 1; /* snoop matching PMT immediately on tune */
        } else {
            g_want_es_count = 0;
            g_want_pmt = 0;
        }
        pthread_mutex_unlock(&g_lock);

        if (st.active) {
            if (st.es_count > 1) {
                LOGI("Channel switch: ts=%u es=%d (pid0=0x%04x, pid1=0x%04x) raw_scrambled=%d",
                     st.ts_index, st.es_count, st.es_pids[0], st.es_pids[1], raw_scrambled_es);
            } else {
                LOGI("Channel switch: ts=%u es=%d (pid0=0x%04x) raw_scrambled=%d",
                     st.ts_index, st.es_count, st.es_pids[0], raw_scrambled_es);
            }
        } else {
            LOGI("Tuner idle (no active channel)");
        }
    }

    /* Standby/wake self-heal: if CA_PMT was sent but all ES PIDs remain scrambled >4s, re-arm */
    if (g_capmt_sent && st.active && post_scrambled_es > 0 && post_scrambled_es == st.es_count) {
        time_t now = time(NULL);
        if (s_sc_stuck_since == 0) {
            s_sc_stuck_since = now;
        } else if ((now - s_sc_stuck_since) >= 4 && (now - s_last_heal) >= 8) {
            s_last_heal = now;
            s_sc_stuck_since = 0;
            LOGW("Descrambler self-heal: ES still scrambled for 4s — re-arming CA_PMT");
            mtal_release_all_filters();
            dvbapi_send_stop();
            g_capmt_sent = 0;
            pthread_mutex_lock(&g_lock);
            g_pmt_ready = 0;
            g_pmt_len = 0;
            g_want_es_count = st.es_count;
            memcpy(g_want_es_pids, st.es_pids, (size_t)st.es_count * sizeof(uint16_t));
            g_want_pmt = 1;
            pthread_mutex_unlock(&g_lock);
        }
    } else {
        s_sc_stuck_since = 0;
    }

    /* If CB40 captured the matching PMT for our ES PIDs, check CA and send CA_PMT to OSCam */
    uint8_t  pmt_copy[4096];
    size_t   pmt_len = 0;
    uint16_t pmt_pid = 0;
    uint8_t  pmt_pidx = 0xFF;
    pthread_mutex_lock(&g_lock);
    if (g_pmt_ready && !g_capmt_sent && g_cur_chan.active) {
        memcpy(pmt_copy, g_pmt_buf, g_pmt_len);
        pmt_len  = g_pmt_len;
        pmt_pid  = g_pmt_pid_found;
        pmt_pidx = g_pmt_pidx_found;
        g_pmt_ready = 0;
        g_want_pmt  = 0;
    }
    pthread_mutex_unlock(&g_lock);

    if (pmt_len > 0) {
        int has_ca = 0;
        (void)pmt_matches_es_pids(pmt_copy, pmt_len, g_cur_chan.es_pids, g_cur_chan.es_count, &has_ca);
        uint16_t sid = rd_be16(pmt_copy + 3);
        g_cur_chan.pmt_pid  = pmt_pid;
        g_cur_chan.pmt_pidx = pmt_pidx;

        if (!has_ca && raw_scrambled_es == 0) {
            LOGI("FTA channel detected: SID=0x%04x pmt=0x%04x(pidx=%u) — no CA descriptors",
                 sid, pmt_pid, pmt_pidx);
        } else {
            uint8_t capmt[2048];
            int capmt_len = build_capmt_from_pmt(pmt_copy, pmt_len, 0, 0, pmt_pid,
                                                 capmt, sizeof(capmt));
            if (capmt_len > 0) {
                if (dvbapi_send_packet(capmt, (size_t)capmt_len) == 0) {
                    g_capmt_sent = 1;
                    LOGI("TX CA_PMT to OSCam: SID=0x%04x pmt_pid=0x%04x(pidx=%u) (%d bytes)",
                         sid, pmt_pid, pmt_pidx, capmt_len);
                }
            } else {
                LOGW("Failed to build CA_PMT from PMT (%zu bytes)", pmt_len);
            }
        }
    }
}

static const char* g_hb_path      = NULL;
static const char* g_session_path = NULL;
static time_t      g_last_hb_boot = 0;

static void write_heartbeat(int force) {
    if (!g_hb_path || !g_hb_path[0]) return;
    struct timespec ts;
    /* /proc/uptime (service.sh and ctl.sh) includes time spent in suspend. */
    if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) return;
    if (!force && (ts.tv_sec - g_last_hb_boot) < 5) return;

    char tmp_path[512];
    int len = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_hb_path);
    if (len <= 0 || (size_t)len >= sizeof(tmp_path)) return;
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "%ld %d %d\n",
                     (long)ts.tv_sec, (int)getpid(), (g_dvbapi_fd >= 0) ? 1 : 0);
    if (n <= 0 || (size_t)n >= sizeof(buf)) return;
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    ssize_t wr;
    do { wr = write(fd, buf, (size_t)n); } while (wr < 0 && errno == EINTR);
    if (close(fd) != 0 || wr != n || rename(tmp_path, g_hb_path) != 0) {
        (void)unlink(tmp_path);
        return;
    }
    g_last_hb_boot = ts.tv_sec;
}

static void daemonize_early(void) {
    pid_t pid = fork();
    if (pid < 0) _exit(1);
    if (pid > 0) _exit(0);
    (void)setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        if (devnull > 2) close(devnull);
    }
}

int main(int argc, char** argv) {
    umask(0077);
    const char* host       = "127.0.0.1";
    uint16_t    port       = 9001;
    const char* log_path   = NULL;
    size_t      max_log_kb = 512;
    int         once_test  = 0;
    int         dump_pids  = 0;
    int         as_daemon  = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) host = argv[++i];
        else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) port = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) log_path = argv[++i];
        else if (strcmp(argv[i], "--max-log-kb") == 0 && i + 1 < argc) max_log_kb = (size_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--heartbeat") == 0 && i + 1 < argc) g_hb_path = argv[++i];
        else if (strcmp(argv[i], "--session-marker") == 0 && i + 1 < argc) g_session_path = argv[++i];
        else if (strcmp(argv[i], "--daemon") == 0 || strcmp(argv[i], "-b") == 0) as_daemon = 1;
        else if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) g_verbose = 1;
        else if (strcmp(argv[i], "--cw-mode") == 0 && i + 1 < argc) g_cw_mode = atoi(argv[++i]);
        else if (strcmp(argv[i], "--desc-mode") == 0 && i + 1 < argc) g_desc_mode = atoi(argv[++i]);
        else if (strcmp(argv[i], "--key-offset") == 0 && i + 1 < argc) g_key_offset = atoi(argv[++i]);
        else if (strcmp(argv[i], "--self-test") == 0) once_test = 1;
        else if (strcmp(argv[i], "--dump-pids") == 0) dump_pids = 1;
    }

    if (as_daemon && !dump_pids && !once_test) {
        daemonize_early();
    }

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);
    signal(SIGPIPE, SIG_IGN);

    log_open(log_path, max_log_kb);

    if (mtal_load(!dump_pids && !once_test) != 0) {
        log_close();
        return 1;
    }

    if (dump_pids) {
        mtal_dump_live_pids();
        mtal_unload();
        log_close();
        return 0;
    }

    LOGI("=== mtal_dvbapi_bridge v1.2 starting (dvbapi v2, OSCam %s:%u, max_log=%zuKB, hb=%s) ===",
         host, port, g_max_log_bytes / 1024, g_hb_path ? g_hb_path : "off");
    write_heartbeat(1);

    while (g_running) {
        write_heartbeat(0);
        if (g_dvbapi_fd < 0) {
            int fd = dvbapi_connect(host, port);
            if (fd < 0) {
                if (once_test) {
                    LOGE("Self-test failed: cannot connect to OSCam %s:%u", host, port);
                    mtal_unload();
                    log_close();
                    _exit(2);
                }
                sleep(3);
                continue;
            }
            pthread_mutex_lock(&g_sock_lock);
            g_dvbapi_fd = fd;
            pthread_mutex_unlock(&g_sock_lock);
            write_heartbeat(1);

            if (once_test) {
                LOGI("Self-test PASSED: MTAL open + OSCam dvbapi v2 handshake OK!");
                close(fd);
                mtal_unload();
                log_close();
                _exit(0);
            }
            /* Trigger immediate channel scan after reconnect */
            memset(&g_cur_chan, 0, sizeof(g_cur_chan));
            g_cur_chan.pmt_pidx = 0xFF;
            g_capmt_sent = 0;
        }

        struct pollfd pfd = { .fd = g_dvbapi_fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 50);
        if (pr > 0) {
            if (dvbapi_handle_incoming(g_dvbapi_fd) < 0) {
                LOGW("OSCam dvbapi disconnected — releasing filters and reconnecting");
                mtal_release_all_filters();
                pthread_mutex_lock(&g_sock_lock);
                close(g_dvbapi_fd);
                g_dvbapi_fd = -1;
                pthread_mutex_unlock(&g_sock_lock);
                write_heartbeat(1);
                g_capmt_sent = 0;
                continue;
            }
        } else if (pr < 0 && errno != EINTR) {
            mtal_release_all_filters();
            pthread_mutex_lock(&g_sock_lock);
            close(g_dvbapi_fd);
            g_dvbapi_fd = -1;
            pthread_mutex_unlock(&g_sock_lock);
            write_heartbeat(1);
            g_capmt_sent = 0;
            continue;
        }

        scan_live_channel();
    }

    mtal_unload();
    pthread_mutex_lock(&g_sock_lock);
    if (g_dvbapi_fd >= 0) { close(g_dvbapi_fd); g_dvbapi_fd = -1; }
    pthread_mutex_unlock(&g_sock_lock);
    if (g_hb_path) (void)unlink(g_hb_path);
    if (g_session_path) (void)unlink(g_session_path);
    LOGI("mtal_dvbapi_bridge stopped cleanly.");
    log_close();
    _exit(0);
}
