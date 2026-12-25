// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef MOGO_TOUCH_TRACE
#include <stdint.h>
void touch_trace_irq(void);
void touch_trace_report(int pressed,unsigned x,unsigned y,const char *fault);
unsigned touch_trace_receive(int lift,int first);
void touch_trace_event(unsigned id,const char *name,int a,int b,unsigned value);
void touch_trace_flush(void);
void tab_touch(unsigned id);
void tab_selected(int target);
void tab_check_pending(void);
#else
#define touch_trace_irq() ((void)0)
#define touch_trace_report(...) ((void)0)
#define touch_trace_event(...) ((void)0)
#define touch_trace_flush() ((void)0)
#define tab_touch(...) ((void)0)
#define tab_selected(...) ((void)0)
#define tab_check_pending() ((void)0)
#endif

/* The UI owns this association for one poll, never across key/timer input. */
#if defined(MOGO_TOUCH_TRACE) && defined(MOGO_TURN_TRACE)
#define MOGO_READER_TOUCH_TRACE 1
extern unsigned reader_touch;
#define reader_event(...) do { if (reader_touch) touch_trace_event(reader_touch,__VA_ARGS__); } while (0)
#else
#define reader_event(...) ((void)0)
#endif
