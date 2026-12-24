/*
 * Addresses in the TT's dio_manager (MHI2_ER_AU43x_P5098, MU1339). The code words are
 * compared before anything is used.
 */
#ifndef CARPLAY_MHI2_RECEIVER_PROFILE_H
#define CARPLAY_MHI2_RECEIVER_PROFILE_H

#include <stdint.h>

#define RX_IMAGE_BASE 0x100000u

/* CDIOController creates the manager, then its next object. */
#define RX_MANAGER_BYTES 1408u
#define RX_MANAGER_NEW 0x172b94u
#define RX_NEXT_NEW 0x172bb8u
#define RX_MANAGER_VTABLE 0x1a6520u

#define RX_SET_INTERFACE 0x15d384u /* return from the "carplay0" property */

#define RX_IAP2_CONNECT 0x156108u /* CDIOManager::iAP2Connect(), as after a mount of the driver */
/* Two pointers in the manager's CSIService: whether the smartphone integrator has registered this
 * receiver, and its answer, whose byte 28 allows EXLAP. */
#define RX_MANAGER_SI 0x570u
#define RX_MANAGER_SI_ANSWER 0x574u

/* The manager's timer that ends dio_manager when CarPlay has not started 6 seconds after iAP2. All
 * code that uses it checks for NULL first. */
#define RX_MANAGER_START_TIMER 0x230u

#define RX_MANAGER_SIZE_PX 0x268u /* width and height, filled in by startService() */

static const struct { uint32_t address, word; } RX_CODE[] = {
    {0x172b84u, 0xe3a00d16u}, /* mov r0, #1408 */
    {0x172b90u, 0xebfe8066u}, /* bl operator new */
    {0x172b9cu, 0xebffa0c8u}, /* bl CDIOManager() */
    {0x172ba4u, 0xe5846038u}, /* controller->manager */
    {0x172bacu, 0xe3a00070u}, /* mov r0, #112 */
    {0x172bb4u, 0xebfe805du}, /* bl operator new */
    {0x1582c0u, 0xe92d40f0u}, {0x15832cu, 0xe2870e19u}, {0x158338u, 0xebff3959u},
    {0x16b730u, 0xe5c321bcu}, {0x16b778u, 0xe583c268u}, {0x16b77cu, 0xe583e26cu},
    {0x16b780u, 0xe583c270u}, {0x16b784u, 0xe583e274u}, {0x16b7c0u, 0xe58311b4u},
    {0x16b7ccu, 0xe583c1b8u}, {0x16b78cu, 0xe583c278u}, {0x16b794u, 0xe583c27cu},
    {0x15d370u, 0xe084c00cu}, {0x15d380u, 0xebfed694u},
    {0x156108u, 0xe92d41f0u}, {0x156120u, 0xe2800fcau}, {0x156440u, 0xebffff30u}, /* bl iAP2Connect() */
    {0x156128u, 0xeb003d42u}, /* bl isExlapGranted(manager + 808) */
    {0x165638u, 0xe5902248u}, {0x165658u, 0xe590224cu}, {0x165664u, 0xe5d2501cu},
    {0x15683cu, 0xe5940230u}, {0x156840u, 0xe3500000u}, {0x156844u, 0x0affffddu}, /* starts it */
    {0x15b9f8u, 0xe5950230u}, {0x15b9fcu, 0xe3500000u}, {0x15ba00u, 0x0a000000u}, /* stops it */
};

#endif
