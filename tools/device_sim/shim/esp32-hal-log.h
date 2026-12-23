#pragma once
#include <stdio.h>
#define log_e(f, ...) fprintf(stderr, "[E] " f "\n", ##__VA_ARGS__)
#define log_w(f, ...) fprintf(stderr, "[W] " f "\n", ##__VA_ARGS__)
#define log_i(f, ...) ((void)0)
#define log_d(f, ...) ((void)0)
#define log_v(f, ...) ((void)0)
