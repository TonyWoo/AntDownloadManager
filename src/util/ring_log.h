#ifndef ANT_RING_LOG_H
#define ANT_RING_LOG_H

#include "common.h"

#define ANT_LOG_CAPACITY 512

typedef enum {
    ANT_LOG_INFO = 0,
    ANT_LOG_OK   = 1,
    ANT_LOG_WARN = 2,
    ANT_LOG_ERR  = 3
} AntLogLevel;

typedef struct {
    uint64_t seq;
    SYSTEMTIME ts;
    int thread_idx; /* -1 = Engine/Probe, 0..15 = Ant #1..#16 */
    AntLogLevel level;
    wchar_t msg[256];
} AntLogEntry;

typedef struct {
    CRITICAL_SECTION lock;
    AntLogEntry entries[ANT_LOG_CAPACITY];
    uint64_t next_seq;
    int head;
    int count;
} AntRingLog;

void ant_log_init(AntRingLog *log);
void ant_log_destroy(AntRingLog *log);
void ant_log_clear(AntRingLog *log);
void ant_log_add(AntRingLog *log, int thread_idx, AntLogLevel level, const wchar_t *fmt, ...);
uint64_t ant_log_latest_seq(AntRingLog *log);
int ant_log_copy(AntRingLog *log, AntLogEntry *out, int max_out, int thread_filter);

#endif /* ANT_RING_LOG_H */
