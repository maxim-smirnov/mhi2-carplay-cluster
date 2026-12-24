/*
 * The wireless phone's messages, for the software that reads them from mm-ipod on a cable.
 *
 * The daemon speaks iAP2 with the phone and passes the messages on through receiver.c. From here
 * they go two ways: phone_status.c writes the files dio_manager reads for the HMI, and the
 * capture library of the cable build (capture.c), loaded into this process, handles route
 * guidance, destinations, car data, calls and covers. What those send goes back to the daemon.
 *
 * Copyright (c) 2026 LuKa (@LuKa_dev); MHI2 TT variant.
 */
#ifndef MHI2_PHONE_LINK_H
#define MHI2_PHONE_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A new wireless session: the daemon counts its messages from the start again. */
void phone_link_reset(void);
/* The payloads of MHI2Q_RBR_IAP2 and MHI2Q_RBR_NOW_PLAYING. */
bool phone_link_input(const uint8_t* payload, size_t len);
bool phone_link_song(const uint8_t* frame, size_t len);
/* MHI2Q_RBR_IAP2_POLL: the length of the message for the phone, 0 for none, -1 for a bad request.
 * It is repeated until its number is acknowledged. */
int phone_link_output(uint32_t acknowledged, uint32_t* number, uint8_t* out, size_t capacity);
/* dio_manager has its "driver" (iap2_connect in phone_link.c) and reads the files. */
bool phone_link_connected(void);

#endif /* MHI2_PHONE_LINK_H */
