#ifndef ANT_SPEED_METER_H
#define ANT_SPEED_METER_H

#include "common.h"

#define ANT_SPEED_BUCKETS 10  /* 10 buckets x 200ms = 2.0s rolling window */

typedef struct {
    volatile LONGLONG pending_bytes;
    uint64_t buckets[ANT_SPEED_BUCKETS];
    int bucket_idx;
    ULONGLONG last_bucket_tick;
    ULONGLONG last_history_tick;
    double current_bps;
    double peak_bps;
    double history[ANT_SPEED_HISTORY];
    int history_head;
    int history_count;
} AntSpeedMeter;

void ant_speed_meter_init(AntSpeedMeter *m);
void ant_speed_meter_reset(AntSpeedMeter *m);
void ant_speed_meter_add_bytes(AntSpeedMeter *m, uint64_t bytes);
void ant_speed_meter_tick(AntSpeedMeter *m);
double ant_speed_meter_get_bps(const AntSpeedMeter *m);
void ant_speed_meter_copy_history(const AntSpeedMeter *m, double *out, int max_count, int *out_count, double *out_peak);

#endif /* ANT_SPEED_METER_H */
