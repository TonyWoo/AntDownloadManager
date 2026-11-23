#include "util/ring_log.h"
#include <stdarg.h>

void ant_log_init(AntRingLog *log) {
    memset(log, 0, sizeof(*log));
    InitializeCriticalSection(&log->lock);
}

void ant_log_destroy(AntRingLog *log) {
    DeleteCriticalSection(&log->lock);
}

void ant_log_clear(AntRingLog *log) {
    EnterCriticalSection(&log->lock);
    log->head = 0;
    log->count = 0;
    log->next_seq++;
    LeaveCriticalSection(&log->lock);
}

void ant_log_add(AntRingLog *log, int thread_idx, AntLogLevel level, const wchar_t *fmt, ...) {
    if (!log || !fmt) return;
    wchar_t buf[256];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 255, fmt, ap);
    va_end(ap);
    buf[255] = L'\0';

    EnterCriticalSection(&log->lock);
    int idx = (log->head + log->count) % ANT_LOG_CAPACITY;
    if (log->count == ANT_LOG_CAPACITY) {
        idx = log->head;
        log->head = (log->head + 1) % ANT_LOG_CAPACITY;
    } else {
        log->count++;
    }
    AntLogEntry *e = &log->entries[idx];
    e->seq = ++log->next_seq;
    GetLocalTime(&e->ts);
    e->thread_idx = thread_idx;
    e->level = level;
    ant_wstrcpy(e->msg, 256, buf);
    LeaveCriticalSection(&log->lock);
}

uint64_t ant_log_latest_seq(AntRingLog *log) {
    if (!log) return 0;
    EnterCriticalSection(&log->lock);
    uint64_t seq = log->next_seq;
    LeaveCriticalSection(&log->lock);
    return seq;
}

/* thread_filter: -2 = all, -1 = engine only, >=0 = specific thread */
int ant_log_copy(AntRingLog *log, AntLogEntry *out, int max_out, int thread_filter) {
    if (!log || !out || max_out <= 0) return 0;
    int copied = 0;
    EnterCriticalSection(&log->lock);
    for (int i = 0; i < log->count && copied < max_out; i++) {
        int idx = (log->head + i) % ANT_LOG_CAPACITY;
        const AntLogEntry *e = &log->entries[idx];
        if (thread_filter == -2 || e->thread_idx == thread_filter) {
            out[copied++] = *e;
        }
    }
    LeaveCriticalSection(&log->lock);
    return copied;
}
