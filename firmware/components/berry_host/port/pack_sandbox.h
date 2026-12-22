#pragma once
#include "berry.h"

#ifdef __cplusplus
extern "C" {
#endif

// Takes away what berry_conf.h has no switch for. Call it on a new VM before
// any script is compiled.
void pack_sandbox_init(bvm* vm);

#ifdef __cplusplus
}
#endif
