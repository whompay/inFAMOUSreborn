/* region_addr.h -- PGM(address): an address of the game program. OID(id): an object id, the 0-based line of
 * USRDIR/cache/oid_manifest.txt. The numbers in the source are those of the European disc (BCES00220); a build for another disc
 * gets that disc's own number from its table, and a number the table does not have is a compile error there.
 * Made with infamous-recomp/tools/region_wrap.py and region_oid.py. */
#pragma once
#ifdef PORT_REGION_US
#include "region_us_addr.h"
#define PGM(x) PGM_##x
#define OID(x) OID_##x
#else
#define PGM(x) x
#define OID(x) x
#endif
