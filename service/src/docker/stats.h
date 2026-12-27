#pragma once
// Live CPU, memory, network and disk numbers of the running containers.
#include "api.h"

namespace docker {

void containerStats(const api::Done &done);

}  // namespace docker
