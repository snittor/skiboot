/* SPDX-License-Identifier: Apache-2.0 OR GPL-2.0-or-later */
/*
 * Performance Monitoring Unit (PMU) Device Tree Generation
 *
 * Copyright 2026 IBM Corp.
 * Author: Shivani Nittor <shivani@linux.ibm.com>
 */

#ifndef __PMU_H
#define __PMU_H

/**
 * pmu_init - Create /pmus/pmu in the skiboot device tree.
 *
 * Only active on POWER10 (proc_gen == proc_gen_p10).
 * Called from main_cpu_entry() after imc_init().
 */
void pmu_init(void);
#endif /* __PMU_H */
