#ifndef ANT_ENGINE_H
#define ANT_ENGINE_H

#include "core/task.h"

bool ant_engine_init(void);
void ant_engine_shutdown(void);

/* Pure algorithmic helpers exposed for unit tests */
void ant_engine_init_segments(AntTask *task);
int  ant_engine_acquire_segment_locked(AntTask *task, int thread_idx, bool *out_stolen);

/* Task execution controls */
bool ant_engine_start_task(AntTask *task);
void ant_engine_pause_task(AntTask *task);
bool ant_engine_stop_and_save_task(AntTask *task);
void ant_engine_stop_and_wait(AntTask *task);

#endif /* ANT_ENGINE_H */
