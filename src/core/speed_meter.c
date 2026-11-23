#include "core/speed_meter.h"

void ant_speed_meter_init(AntSpeedMeter *m) {
    memset(m, 0, sizeof(*m));
    ULONGLONG now = GetTickCount64();
    m->last_bucket_tick = now;
    m->last_history_tick = now;
}

void ant_speed_meter_reset(AntSpeedMeter *m) {
    ant_speed_meter_init(m);
}

void ant_speed_meter_add_bytes(AntSpeedMeter *m, uint64_t bytes) {
    if (!m || bytes == 0) return;
    InterlockedAdd64(&m->pending_bytes, (LONGLONG)bytes);
}

void ant_speed_meter_tick(AntSpeedMeter *m) {
    if (!m) return;
    ULONGLONG now = GetTickCount64();
    LONGLONG added = InterlockedExchange64(&m->pending_bytes, 0);

    ULONGLONG elapsed = now - m->last_bucket_tick;
    if (elapsed >= 200) {
        int steps = (int)(elapsed / 200);
        if (steps >= ANT_SPEED_BUCKETS) {
            memset(m->buckets, 0, sizeof(m->buckets));
            m->bucket_idx = 0;
        } else {
            for (int i = 0; i < steps; i++) {
                m->bucket_idx = (m->bucket_idx + 1) % ANT_SPEED_BUCKETS;
                m->buckets[m->bucket_idx] = 0;
            }
        }
        m->last_bucket_tick = now;
    }

    if (added > 0) {
        m->buckets[m->bucket_idx] += (uint64_t)added;
    }

    uint64_t sum = 0;
    for (int i = 0; i < ANT_SPEED_BUCKETS; i++) {
        sum += m->buckets[i];
    }
    /* Window covers ANT_SPEED_BUCKETS * 0.2s = 2.0s */
    m->current_bps = (double)sum / ((double)ANT_SPEED_BUCKETS * 0.2);
    if (m->current_bps > m->peak_bps) {
        m->peak_bps = m->current_bps;
    }

    if (now - m->last_history_tick >= 1000) {
        int sec_steps = (int)((now - m->last_history_tick) / 1000);
        if (sec_steps > ANT_SPEED_HISTORY) sec_steps = ANT_SPEED_HISTORY;
        for (int s = 0; s < sec_steps; s++) {
            int idx = (m->history_head + m->history_count) % ANT_SPEED_HISTORY;
            if (m->history_count == ANT_SPEED_HISTORY) {
                idx = m->history_head;
                m->history_head = (m->history_head + 1) % ANT_SPEED_HISTORY;
            } else {
                m->history_count++;
            }
            m->history[idx] = (s == sec_steps - 1) ? m->current_bps : 0.0;
        }
        m->last_history_tick = now;
    }
}

double ant_speed_meter_get_bps(const AntSpeedMeter *m) {
    return m ? m->current_bps : 0.0;
}

void ant_speed_meter_copy_history(const AntSpeedMeter *m, double *out, int max_count, int *out_count, double *out_peak) {
    if (!m || !out || max_count <= 0) {
        if (out_count) *out_count = 0;
        if (out_peak) *out_peak = 0.0;
        return;
    }
    int n = m->history_count;
    if (n > max_count) n = max_count;
    int start_offset = m->history_count - n;
    double peak = 0.0;
    for (int i = 0; i < n; i++) {
        int idx = (m->history_head + start_offset + i) % ANT_SPEED_HISTORY;
        out[i] = m->history[idx];
        if (out[i] > peak) peak = out[i];
    }
    if (out_count) *out_count = n;
    if (out_peak) *out_peak = peak > m->peak_bps ? peak : m->peak_bps;
}
