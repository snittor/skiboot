// SPDX-License-Identifier: Apache-2.0 OR GPL-2.0-or-later
/*
 * Performance Monitoring Unit (PMU) Device Tree Generation
 *
 * Describes the core PMU of the processor under /pmus/pmu so that the
 * OS perf driver can build its event list, event encoding and scheduling
 * constraints from the device tree (ibm,power-pmu binding).
 *
 * Copyright 2026 IBM Corp.
 * Author: Shivani Nittor <shivani@linux.ibm.com>
 */

#define pr_fmt(fmt) "PMU: " fmt

#include <skiboot.h>
#include <device.h>
#include <processor.h>
#include <pmu.h>

#define NO_CONDITION	(-1)

/* Values of the ibm,constraint-type property. */
#define COND_MARKED	1
#define COND_THRESHOLD	2
#define COND_L1		3
#define COND_BHRB	4
#define COND_RADIX	6

#define HI32(x)		((u32)((u64)(x) >> 32))
#define LO32(x)		((u32)(x))

static void add_counter(struct dt_node *parent, u32 number, u32 spr)
{
	char name[16];
	struct dt_node *n;

	snprintf(name, sizeof(name), "pmc%u", number);
	n = dt_new(parent, name);
	dt_add_property_cells(n, "width", 32);
	dt_add_property_cells(n, "base-addr", spr);
}

static void add_ctrl_reg(struct dt_node *parent, u32 id, u32 spr,
			 const char *name)
{
	struct dt_node *n = dt_new_addr(parent, "ctrl-reg", id);

	dt_add_property_cells(n, "reg", id);
	dt_add_property_cells(n, "base-reg", spr);
	dt_add_property_cells(n, "width", 64);
	dt_add_property_string(n, "reg-name", name);
}

/* Field copied to a fixed position of a control register. */
static void add_fixed_field(struct dt_node *parent, const char *name,
			    u32 first, u32 last, u32 mmcr,
			    u32 target_first, u32 target_last)
{
	struct dt_node *n = dt_new(parent, name);

	dt_add_property_cells(n, "bits", first, last);
	dt_add_property_cells(n, "ibm,length", last - first + 1);
	dt_add_property_cells(n, "ibm,mmcr", mmcr);
	dt_add_property_cells(n, "ibm,target-fields",
			     target_first, target_last);
}

/* Field copied to a per-counter position: base - counter * shift. */
static void add_pmc_field(struct dt_node *parent, const char *name,
			  u32 first, u32 last, u32 mmcr,
			  u32 base, u32 shift)
{
	struct dt_node *n = dt_new(parent, name);

	dt_add_property_cells(n, "bits", first, last);
	dt_add_property_cells(n, "ibm,length", last - first + 1);
	dt_add_property_cells(n, "ibm,mmcr", mmcr);
	dt_add_property_cells(n, "ibm,target-field-base", base);
	dt_add_property_cells(n, "ibm,target-field-shift", shift);
}

/* Counter-select field. The driver handles this field specially. */
static void add_pmcx_field(struct dt_node *parent, u32 first, u32 last,
			   u32 mmcr)
{
	struct dt_node *n = dt_new(parent, "PMCx");

	dt_add_property_cells(n, "bits", first, last);
	dt_add_property_cells(n, "ibm,length", last - first + 1);
	dt_add_property_cells(n, "ibm,mmcr", mmcr);
}

static void add_event_code_format(struct dt_node *pmu)
{
	struct dt_node *fmt = dt_new(pmu, "event-code-format");

	add_fixed_field(fmt, "IFM", 60, 61, 4, 30, 31);
	add_pmc_field(fmt, "SRC_MMCR3", 45, 59, 3, 64, 15);
	add_fixed_field(fmt, "L2L3_SELECT", 40, 44, 2, 3, 7);
	add_fixed_field(fmt, "THRESH_START", 36, 39, 4, 12, 15);
	add_fixed_field(fmt, "THRESH_STOP", 32, 35, 4, 8, 11);
	add_fixed_field(fmt, "THRESH_SEL", 29, 31, 4, 16, 18);
	add_fixed_field(fmt, "RAND_SAMP_ELIG", 26, 28, 4, 4, 6);
	add_fixed_field(fmt, "RAND_SAMP_MODE", 24, 25, 4, 1, 2);
	add_fixed_field(fmt, "SDAR_MODE", 22, 23, 4, 42, 43);
	add_fixed_field(fmt, "DC_RLD_QUAL", 21, 21, 1, 47, 47);
	add_fixed_field(fmt, "IC_RLD_QUAL", 20, 20, 1, 46, 46);
	add_pmcx_field(fmt, 16, 19, 1);
	add_pmc_field(fmt, "PMCxUNIT", 12, 15, 1, 64, 4);
	add_pmc_field(fmt, "PMCxCOMB", 10, 11, 1, 40, 2);
	add_fixed_field(fmt, "RADIX_SCOPE_QUAL", 9, 9, 1, 45, 45);
	add_fixed_field(fmt, "MARK", 8, 8, 4, 0, 0);
	add_pmc_field(fmt, "PMCxSEL", 0, 7, 1, 32, 8);
}

/* Constraint computed from a field of the event code. */
static struct dt_node *add_constraint_field(struct dt_node *parent,
					    const char *name, int type,
					    u32 event_mask, u32 event_shift,
					    u64 constraint_mask,
					    u32 constraint_shift)
{
	struct dt_node *n = dt_new(parent, name);

	if (type != NO_CONDITION)
		dt_add_property_cells(n, "ibm,constraint-type", type);
	dt_add_property_cells(n, "event-mask", event_mask);
	dt_add_property_cells(n, "event-shift", event_shift);
	dt_add_property_cells(n, "constraint-mask",
			     HI32(constraint_mask), LO32(constraint_mask));
	dt_add_property_cells(n, "constraint-shift", constraint_shift);

	return n;
}

static void add_restricted_counter(struct dt_node *parent, u32 pmc,
				   u64 event)
{
	char name[32];
	struct dt_node *n;

	snprintf(name, sizeof(name), "restricted-counter-%u", pmc);
	n = dt_new(parent, name);
	dt_add_property_cells(n, "pmc", pmc);
	dt_add_property_cells(n, "valid-events", HI32(event), LO32(event));
}

static void add_privilege(struct dt_node *parent, const char *mode)
{
	struct dt_node *n = dt_new(parent, mode);

	dt_add_property_string(n, "mode", mode);
}

static void add_constraints(struct dt_node *pmu)
{
	struct dt_node *cnst = dt_new(pmu, "constraints");
	struct dt_node *n, *thr, *cache;

	/* Counters 5 and 6 count a single event each. */
	n = dt_new(cnst, "pmc-constraints");
	dt_add_property_cells(n, "max-counter", 6);
	add_restricted_counter(n, 5, 0x500fa);
	add_restricted_counter(n, 6, 0x600f4);

	add_constraint_field(cnst, "sample", COND_MARKED, 0x1f, 24,
			     0x001f0000ULL, 16);

	thr = dt_new(cnst, "threshold");
	dt_add_property(thr, "supported", NULL, 0);
	add_constraint_field(thr, "thresh-sel", COND_THRESHOLD, 0x7, 29,
			     0x0000000700000000ULL, 32);
	add_constraint_field(thr, "thresh-cmp", COND_THRESHOLD, 0x3ff, 40,
			     0x003ff80000000000ULL, 43);
	add_constraint_field(thr, "thresh-ctl", COND_THRESHOLD, 0xff, 32,
			     0x000007f800000000ULL, 35);

	cache = dt_new(cnst, "cache");
	dt_add_property_cells(cache, "supported-units", 6, 7, 8, 9);
	dt_add_property_cells(cache, "cache-selector-mask", 0x7);
	dt_add_property(cache, "require-cache-selector-zero", NULL, 0);
	add_constraint_field(cache, "cache-group", NO_CONDITION, 0xff, 0,
			     0x7f80000000000000ULL, 55);
	n = dt_new(cache, "cache-pmc4");
	dt_add_property_cells(n, "constraint-mask", 0x00400000, 0x00000000);
	dt_add_property_cells(n, "constraint-shift", 54);
	add_constraint_field(cache, "l2l3-group", NO_CONDITION, 0x1f, 40,
			     0x0f80000000000000ULL, 55);

	n = dt_new(cnst, "grouping");
	dt_add_property_cells(n, "group-constraint-mask", 0);
	dt_add_property_cells(n, "group-constraint-value", 0);

	n = add_constraint_field(cnst, "ebb", NO_CONDITION, 0x1, 63,
				 0x01000000ULL, 24);
	dt_add_property(n, "require-pmc", NULL, 0);

	n = add_constraint_field(cnst, "bhrb", COND_BHRB, 0x3, 60,
				 0x06000000ULL, 25);
	dt_add_property(n, "requires-ebb", NULL, 0);

	add_constraint_field(cnst, "l1-qualifier", COND_L1, 0x3, 20,
			     0x00c00000ULL, 22);
	add_constraint_field(cnst, "radix-scope", COND_RADIX, 0x1, 9,
			     0x00200000ULL, 21);

	n = dt_new(cnst, "nc");
	dt_add_property_cells(n, "constraint-mask", 0x00000000, 0x00008000);
	dt_add_property_cells(n, "shift", 12);
	dt_add_property_cells(n, "increment", 1);

	n = dt_new(cnst, "privilege");
	add_privilege(n, "user");
	add_privilege(n, "kernel");
	add_privilege(n, "hv");

	n = dt_new(cnst, "alternatives");
	dt_add_property(n, "supported", NULL, 0);
}

static void add_event(struct dt_node *parent, const char *name, u64 code,
		      const char *category, const char *class,
		      const char *description)
{
	struct dt_node *n = dt_new(parent, name);

	if (HI32(code))
		dt_add_property_cells(n, "event-code", HI32(code), LO32(code));
	else
		dt_add_property_cells(n, "event-code", LO32(code));

	if (category)
		dt_add_property_string(n, "event-category", category);
	if (class)
		dt_add_property_string(n, "event-class", class);
	dt_add_property_string(n, "event-description", description);
	dt_add_property_string(n, "status", "okay");
}

static void add_events(struct dt_node *pmu)
{
	struct dt_node *events = dt_new(pmu, "events");

	add_event(events, "cpu-cycles", 0x600f4, "core", "primary",
		  "Processor cycles");
	add_event(events, "cpu-cycles-alt", 0x0001e, "core", "alternative",
		  "Processor cycles (alternate encoding)");
	add_event(events, "instructions", 0x500fa, "core", "primary",
		  "Instructions completed");
	add_event(events, "instructions-alt", 0x00002, "core", "alternative",
		  "Instructions completed (alternate encoding)");
	add_event(events, "stalled-cycles-frontend", 0x100f8, "core", "primary",
		  "Cycles in which instruction dispatch is stalled");
	add_event(events, "stalled-cycles-backend", 0x30008, "core", "primary",
		  "Cycles in which the execution units are stalled");
	add_event(events, "branch-instructions", 0x4d05e, "branch", "primary",
		  "Branch instructions completed");
	add_event(events, "branch-misses", 0x400f6, "branch", "primary",
		  "Mispredicted branch instructions completed");
	add_event(events, "branch-loads", 0x4d05e, "branch", "primary",
		  "Branch instructions completed");
	add_event(events, "branch-load-misses", 0x400f6, "branch", "primary",
		  "Mispredicted branch instructions completed");
	add_event(events, "branch-finished", 0x2f04a, "branch", "primary",
		  "Branch instructions finished execution");
	add_event(events, "branch-mispredict-finished", 0x3e098, "branch", "primary",
		  "Mispredicted branch instructions finished");
	add_event(events, "L1-dcache-loads", 0x100fc, "cache", "primary",
		  "L1 D-cache load references counted at finish, gated by reject");
	add_event(events, "L1-dcache-load-misses", 0x3e054, "cache", "primary",
		  "Load missed L1");
	add_event(events, "L1-dcache-demand-load-misses", 0x400f0, "cache", "primary",
		  "Completed demand loads that missed in L1");
	add_event(events, "L1-dcache-store-misses", 0x300f0, "cache", "primary",
		  "Store missed L1");
	add_event(events, "L1-dcache-prefetches", 0x1002c, "cache", "primary",
		  "L1 cache data prefetches");
	add_event(events, "L1-icache-load-misses", 0x200fc, "cache", "primary",
		  "Demand instruction cache miss");
	add_event(events, "L1-icache-loads", 0x04080, "cache", "primary",
		  "Instruction fetches from L1");
	add_event(events, "L1-icache-prefetches", 0x040a0, "cache", "primary",
		  "Instruction prefetch written into IL1");
	add_event(events, "L1-icache-load-misses-alt", 0x003f00000001c040ULL,
		  "cache", "primary",
		  "Instruction demand sectors written into IL1");
	add_event(events, "cache-references", 0x100fc, "cache", "primary",
		  "L1 D-cache load references counted at finish, gated by reject");
	add_event(events, "cache-misses", 0x3e054, "cache", "primary",
		  "Load missed L1");
	add_event(events, "LLC-loads", 0x001340000001c040ULL,
		  "cache", "primary",
		  "Data cache reloaded from the local core's L3 due to a demand load");
	add_event(events, "LLC-load-misses", 0x300fe, "cache", "primary",
		  "Demand load L3 miss (not L2 hit and not L3 hit)");
	add_event(events, "LLC-stores", 0x0000010000046080ULL,
		  "cache", "primary",
		  "All successful D-side store dispatches for this thread");
	add_event(events, "LLC-store-misses", 0x26880, "cache", "primary",
		  "D-side store dispatches for this thread that were L2 misses");
	add_event(events, "LLC-prefetches", 0x0000100000016080ULL,
		  "cache", "primary",
		  "Total hardware L3 prefetches (load and store)");
	add_event(events, "dTLB-load-misses", 0x300fc, "tlb", "primary",
		  "Data PTEG reload");
	add_event(events, "iTLB-load-misses", 0x400fc, "tlb", "primary",
		  "ITLB reloaded");
	add_event(events, "mem-loads", 0x00000035340401e0ULL,
		  "memory", "primary",
		  "Memory load operations (marked instruction sampling)");
	add_event(events, "mem-stores", 0x000000353c0401e0ULL,
		  "memory", "primary",
		  "Memory store operations (marked instruction sampling)");
}

void pmu_init(void)
{
	struct dt_node *pmus, *pmu, *counters, *ctrl_regs;

	if (proc_gen != proc_gen_p10 && proc_gen != proc_gen_p11) {
		prlog(PR_DEBUG, "Not POWER10/11, no PMU node created\n");
		return;
	}

	/* The boot firmware may already have supplied the node */
	if (dt_find_by_path(dt_root, "/pmus/pmu")) {
		prlog(PR_NOTICE, "/pmus/pmu already present, keeping it\n");
		return;
	}

	pmus = dt_find_by_path(dt_root, "/pmus");
	if (!pmus)
		pmus = dt_new(dt_root, "pmus");
	assert(pmus);

	pmu = dt_new(pmus, "pmu");
	assert(pmu);
	dt_add_property_string(pmu, "compatible", "ibm,power-pmu");
	dt_add_property_string(pmu, "pmu-name", "power10");
	dt_add_property_string(pmu, "pmu-version", "ISA-3.1");
	dt_add_property_string(pmu, "platform", "ibm,power10");
	dt_add_property_string(pmu, "status", "okay");
	dt_add_property_cells(pmu, "ibm,nr-pmc", 6);

	counters = dt_new(pmu, "counters");
	add_counter(counters, 1, 787);
	add_counter(counters, 2, 788);
	add_counter(counters, 3, 789);
	add_counter(counters, 4, 790);
	add_counter(counters, 5, 791);
	add_counter(counters, 6, 792);

	ctrl_regs = dt_new(pmu, "ctrl-regs");
	dt_add_property_cells(ctrl_regs, "#address-cells", 1);
	dt_add_property_cells(ctrl_regs, "#size-cells", 0);
	add_ctrl_reg(ctrl_regs, 0, 795, "MMCR0");
	add_ctrl_reg(ctrl_regs, 1, 798, "MMCR1");
	add_ctrl_reg(ctrl_regs, 2, 785, "MMCR2");
	add_ctrl_reg(ctrl_regs, 3, 754, "MMCR3");
	add_ctrl_reg(ctrl_regs, 4, 786, "MMCRA");

	add_event_code_format(pmu);
	add_constraints(pmu);
	add_events(pmu);

	prlog(PR_NOTICE, "Created /pmus/pmu for POWER10\n");
}
