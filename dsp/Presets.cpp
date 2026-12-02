/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Presets.h"

namespace rv
{
const Program FACTORY[NFACTORY] = {[] {
    Program p;
    programInit(p);
    return p;
}()};
} // namespace rv
