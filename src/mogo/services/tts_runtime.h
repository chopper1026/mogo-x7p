#pragma once
#include "tts.h"
#include <stdint.h>

uint32_t tts_card_session(void);
bool tts_thread(const char *name,void (*entry)(void *),void *arg,unsigned bytes,unsigned priority);
bool tts_signals_init(unsigned count);
void tts_signal(unsigned id);
void tts_wait(unsigned id);
int64_t tts_clock_us(void);
bool tts_network_acquire(void);
bool tts_network_ready(bool (*cancel)(void));
void tts_network_release(void);
tts_state_t tts_output_open(bool (*cancel)(void));
tts_state_t tts_output_write(const int16_t *data,size_t samples);
// Player thread only. Consume speaker starvation since the last poll.
bool tts_output_starved(void);
// Hold the unrendered block across speaker underrun and restart the gain ramp.
tts_state_t tts_output_recover(void);
bool tts_output_close(bool drain);
