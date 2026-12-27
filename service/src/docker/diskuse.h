#pragma once
// What Docker uses on the disk, and the big clean-up.
#include "api.h"

namespace docker {

void systemDf(const api::Done &done);
void systemPrune(bool containers, bool images, bool volumes, bool networks, bool builder, const api::Done &done);

}  // namespace docker
