// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { LOG_PART_BYTES=65536 };
typedef struct { bool header,event; } log_parser_t;
bool log_receipt_code(const char *value);
bool log_part_valid(log_parser_t *state,const char *data,size_t size);
bool log_ticket_valid(const char *ticket);
