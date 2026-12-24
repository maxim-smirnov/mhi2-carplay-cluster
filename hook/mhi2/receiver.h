/*
 * The TT's wireless receiver (receiver.c), for the other parts of its library.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_RECEIVER_H
#define MHI2_RECEIVER_H

#include <stdbool.h>

/* This process is the known dio_manager, started for wireless CarPlay. */
bool receiver_enabled(void);

#endif /* MHI2_RECEIVER_H */
