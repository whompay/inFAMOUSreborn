#pragma once

/* RGN(european, us): the value for the disc region selected by CMake's PORT_REGION. */
#ifdef PORT_REGION_US
#define RGN(eu, us) us
#else
#define RGN(eu, us) eu
#endif
