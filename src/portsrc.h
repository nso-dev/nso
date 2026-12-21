/* portsrc.h - NSO's module adapter embedded in nso. The PC Ports tab stages it (as
 * sdk/nsomod.h inside the build's NSO_DIR) before a build port's own nobuild.c runs; the
 * build recipe itself is the port's nobuild.c, in the port's repository, spawned by portget_ui.h
 * from C - there is no separate recipe script. */
#ifndef NSO_PORTSRC_H
#define NSO_PORTSRC_H

#include <stddef.h>

static const unsigned char portsrc_api[] = {
#embed "../sdk/nsomod.h"
};

#endif /* NSO_PORTSRC_H */