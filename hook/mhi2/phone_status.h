/*
 * What the phone plays, its call and its network, in the files the HMI's software reads.
 *
 * On a cable mm-ipod writes them to /ramdisk/pps/iap2 and dio_manager passes them on to the HMI.
 * Without a cable there is no mm-ipod, so this writes the same two objects, with the names and
 * values of the stock driver, from the messages the wireless daemon received.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_PHONE_STATUS_H
#define MHI2_PHONE_STATUS_H

#include <stddef.h>
#include <stdint.h>

#ifndef PHONE_STATUS_DIR
#define PHONE_STATUS_DIR "/ramdisk/pps/iap2"
#endif

/* Creates the files, empty, as mm-ipod does when it starts. They must exist before dio_manager
 * looks for them, which it does only once. */
void phone_status_open(void);
/* A new link to the phone. */
void phone_status_begin(void);
/* One complete control message. Others than song, call and network are ignored. */
void phone_status_message(const uint8_t* frame, size_t len);

#endif /* MHI2_PHONE_STATUS_H */
