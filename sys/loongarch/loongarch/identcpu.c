/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2024-2026 Xiaoqiang Zhao <zhaoxiaoqiang007@gmail.com>
 */

#include "opt_platform.h"

#include <sys/cdefs.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/ctype.h>
#include <sys/kernel.h>
#include <sys/libkern.h>
#include <sys/pcpu.h>
#include <sys/sbuf.h>
#include <sys/sysctl.h>

#include <machine/cpu.h>
#include <machine/cpufunc.h>
#include <machine/elf.h>
#include <machine/md_var.h>

#ifdef FDT
#include <dev/fdt/fdt_common.h>
#include <dev/ofw/openfirm.h>
#include <dev/ofw/ofw_bus_subr.h>
#endif

const char machine[] = "loongarch";

SYSCTL_CONST_STRING(_hw, HW_MACHINE, machine, CTLFLAG_RD | CTLFLAG_CAPRD,
    machine, "Machine class");

static char cpu_model[64];
SYSCTL_STRING(_hw, HW_MODEL, model, CTLFLAG_RD | CTLFLAG_CAPRD,
    cpu_model, sizeof(cpu_model), "Machine model");

struct cpu_desc cpu_desc[MAXCPU];

/*
 * Micro-architecture tables.  The series is the Series ID field (bits 15:12)
 * of the PRID register (CPUCFG0).
 */
struct series_entry {
	uint32_t	series_id;
	const char	*series_name;
};

#define SERIES_END	{ 0xffffffffu, NULL }

#define CPU_VENDOR_UNIMPL 0
#define CPU_VENDOR_LOONGSON PRID_COMP_LOONGSON


static const struct series_entry loongson_series[] = {
	{ PRID_SERIES_LA132, "LA132" },
	{ PRID_SERIES_LA264, "LA264" },
	{ PRID_SERIES_LA364, "LA364" },
	{ PRID_SERIES_LA464, "LA464" },
	{ PRID_SERIES_LA664, "LA664" },
	SERIES_END,
};

/*
 * Known CPU vendor table.
 */
static const struct {
	uint32_t			vendor_id;
	const char			*vendor_name;
	const struct series_entry	*series_table;
} cpu_vendors[] = {
	{ CPU_VENDOR_LOONGSON, "Loongson", loongson_series },
	{ CPU_VENDOR_UNIMPL, "Unspecified", NULL },
};

enum cpu_capsrc {
	CAPS_CPUCFG1,
	CAPS_CPUCFG2,
	CAPS_CPUCFG6,
	CAPS_CPUCFG8,
	CAPS_IOCSR,
	CAPS_NREGS
};

struct cpu_cap {
	enum cpu_capsrc	src;
	uint32_t	mask;
	uint64_t	option;
	u_int		hwcap;
};

/*
 * LBT needs kernel support for the SCR0-3 and x86/ARM eflags state that
 * FreeBSD does not provide, so the bits stay out of AT_HWCAP.
 */
static const struct cpu_cap cpu_caps[] = {
	{ CAPS_CPUCFG1,	CPUCFG1_IOCSR,		LOONGARCH_CPU_IOCSR,	0 },
	{ CAPS_CPUCFG1,	CPUCFG1_UAL,		LOONGARCH_CPU_UAL,
	    HWCAP_LOONGARCH_UAL },
	{ CAPS_CPUCFG1,	CPUCFG1_CRC32,		LOONGARCH_CPU_CRC32,
	    HWCAP_LOONGARCH_CRC32 },
	{ CAPS_CPUCFG1,	CPUCFG1_MSGINT,		LOONGARCH_CPU_MSGINT,	0 },
	{ CAPS_CPUCFG2,	CPUCFG2_FP,		LOONGARCH_CPU_FPU,
	    HWCAP_LOONGARCH_FPU },
	{ CAPS_CPUCFG2,	CPUCFG2_LSX,		LOONGARCH_CPU_LSX,
	    HWCAP_LOONGARCH_LSX },
	{ CAPS_CPUCFG2,	CPUCFG2_LASX,		LOONGARCH_CPU_LASX,
	    HWCAP_LOONGARCH_LASX },
	{ CAPS_CPUCFG2,	CPUCFG2_COMPLEX,	LOONGARCH_CPU_COMPLEX,
	    HWCAP_LOONGARCH_COMPLEX },
	{ CAPS_CPUCFG2,	CPUCFG2_CRYPTO,		LOONGARCH_CPU_CRYPTO,
	    HWCAP_LOONGARCH_CRYPTO },
	{ CAPS_CPUCFG2,	CPUCFG2_LVZP,		LOONGARCH_CPU_LVZ,
	    HWCAP_LOONGARCH_LVZ },
	{ CAPS_CPUCFG2,	CPUCFG2_X86BT,		LOONGARCH_CPU_LBT_X86,	0 },
	{ CAPS_CPUCFG2,	CPUCFG2_ARMBT,		LOONGARCH_CPU_LBT_ARM,	0 },
	{ CAPS_CPUCFG2,	CPUCFG2_MIPSBT,		LOONGARCH_CPU_LBT_MIPS,	0 },
	{ CAPS_CPUCFG2,	CPUCFG2_LSPW,		LOONGARCH_CPU_LSPW,
	    HWCAP_LOONGARCH_LSPW },
	{ CAPS_CPUCFG2,	CPUCFG2_LAM,		LOONGARCH_CPU_LAM,
	    HWCAP_LOONGARCH_LAM },
	{ CAPS_CPUCFG2,	CPUCFG2_LAM_BH,		LOONGARCH_CPU_LAM_BH,
	    HWCAP_LOONGARCH_LAM_BH },
	{ CAPS_CPUCFG2,	CPUCFG2_LAMCAS,		LOONGARCH_CPU_LAMCAS,
	    HWCAP_LOONGARCH_LAMCAS },
	{ CAPS_CPUCFG2,	CPUCFG2_SCQ,		LOONGARCH_CPU_SCQ,
	    HWCAP_LOONGARCH_SCQ },
	{ CAPS_CPUCFG2,	CPUCFG2_PTW,		LOONGARCH_CPU_PTW,
	    HWCAP_LOONGARCH_PTW },
	{ CAPS_CPUCFG2,	CPUCFG2_DIV32,		LOONGARCH_CPU_DIV32,
	    HWCAP_LOONGARCH_DIV32 },
	{ CAPS_CPUCFG6,	CPUCFG6_PMP,		LOONGARCH_CPU_PMP,	0 },
	{ CAPS_CPUCFG8,	CPUCFG8_S2TGID,		LOONGARCH_CPU_GUESTID,	0 },
	{ CAPS_IOCSR,	IOCSRF_CSRIPI,		LOONGARCH_CPU_CSRIPI,	0 },
	{ CAPS_IOCSR,	IOCSRF_EXTIOI,		LOONGARCH_CPU_EXTIOI,	0 },
	{ CAPS_IOCSR,	IOCSRF_FREQSCALE,	LOONGARCH_CPU_SCALEFREQ, 0 },
	{ CAPS_IOCSR,	IOCSRF_FLATMODE,	LOONGARCH_CPU_FLATMODE,	0 },
	{ CAPS_IOCSR,	IOCSRF_EIODECODE,	LOONGARCH_CPU_EIODECODE, 0 },
	{ CAPS_IOCSR,	IOCSRF_AVEC,		LOONGARCH_CPU_AVECINT,	0 },
	{ CAPS_IOCSR,	IOCSRF_REDIRECT,	LOONGARCH_CPU_REDIRECTINT, 0 },
	{ CAPS_IOCSR,	IOCSRF_VM,		LOONGARCH_CPU_HYPERVISOR, 0 },
};

static unsigned long
lsb_mask(u_int bits)
{

	if (bits == 0)
		return (0);
	if (bits >= sizeof(u_long) * 8)
		return (~0UL);
	return (_GENMASK(bits - 1, 0));
}

static void
probe_caps(struct cpuinfo_loongarch *c, uint32_t config1)
{
	const struct cpu_cap *cap;
	uint64_t regs[CAPS_NREGS];
	u_int i;

	regs[CAPS_CPUCFG1] = config1;
	regs[CAPS_CPUCFG2] = read_cpucfg(LOONGARCH_CPUCFG2);
	regs[CAPS_CPUCFG6] = read_cpucfg(LOONGARCH_CPUCFG6);
	regs[CAPS_CPUCFG8] = read_cpucfg(LOONGARCH_CPUCFG8);
	regs[CAPS_IOCSR] = (config1 & CPUCFG1_IOCSR) != 0 ?
	    iocsr_read32(LOONGARCH_IOCSR_FEATURES) : 0;

	/* Architecture-mandated; watch.c has its own fallback. */
	c->options = LOONGARCH_CPU_CPUCFG | LOONGARCH_CPU_CSR |
	    LOONGARCH_CPU_TLB | LOONGARCH_CPU_VINT | LOONGARCH_CPU_WATCH;
	c->hwcap = HWCAP_LOONGARCH_CPUCFG;

	for (i = 0; i < nitems(cpu_caps); i++) {
		cap = &cpu_caps[i];
		if ((regs[cap->src] & cap->mask) == 0)
			continue;
		c->options |= cap->option;
		c->hwcap |= cap->hwcap;
	}
}

static void
probe_mmu(struct cpuinfo_loongarch *c)
{
	uint64_t config;

	config = csr_read32(LOONGARCH_CSR_ASID);
	config = (config & CSR_ASID_BIT) >> CSR_ASID_BIT_SHIFT;
	c->asid_mask = lsb_mask(config);

	config = read_csr_prcfg1();
	c->ksave_mask = lsb_mask(config & CSR_CONF1_KSNUM);
	c->ksave_mask &= ~(EXC_KSAVE_MASK | PERCPU_KSAVE_MASK | (1U << 5));
}

static void
probe_tlb(struct cpuinfo_loongarch *c)
{
	uint64_t config;
	u_int type;

	config = read_csr_prcfg3();
	type = (config & CSR_CONF3_TLBTYPE) >> CSR_CONF3_TLBTYPE_SHIFT;

	c->tlbsizemtlb = 0;
	c->tlbsizestlbsets = 0;
	c->tlbsizestlbways = 0;

	/* Type 1 has the machine TLB only, type 2 adds a set-assoc STLB. */
	if (type == 1 || type == 2)
		c->tlbsizemtlb = ((config & CSR_CONF3_MTLBSIZE) >>
		    CSR_CONF3_MTLBSIZE_SHIFT) + 1;

	if (type == 2) {
		c->tlbsizestlbsets = 1 <<
		    ((config & CSR_CONF3_STLBIDX) >> CSR_CONF3_STLBIDX_SHIFT);
		c->tlbsizestlbways = ((config & CSR_CONF3_STLBWAYS) >>
		    CSR_CONF3_STLBWAYS_SHIFT) + 1;
	}

	c->tlbsize = c->tlbsizemtlb +
	    c->tlbsizestlbsets * c->tlbsizestlbways;
}

static void
identify_cpu_features(u_int cpu, struct cpu_desc *desc)
{

	probe_caps(&desc->cpuinfo, desc->cpuinfo.arch);
	probe_mmu(&desc->cpuinfo);
	probe_tlb(&desc->cpuinfo);
}

/*
 * Update kernel/user global state based on the feature parsing results, stored
 * in desc.
 *
 * We keep only the subset of values common to all CPUs.
 */
static void
update_global_capabilities(u_int cpu, struct cpu_desc *desc)
{
#define UPDATE_CAP(t, v)				\
	do {						\
		if (cpu == 0) {				\
			(t) = (v);			\
		} else {				\
			(t) &= (v);			\
		}					\
	} while (0)

	/* Update the capabilities exposed to userspace via AT_HWCAP. */
	UPDATE_CAP(elf_hwcap, (u_long)desc->cpuinfo.hwcap);
#undef UPDATE_CAP
}

static void
identify_cpu_ids(struct cpu_desc *desc)
{
	const struct series_entry *table = NULL;
	uint32_t vendor;
	int i;

	desc->cpu_vendor_name = "Unknown";
	desc->cpu_series_name = "Unknown";

	vendor = desc->cpuinfo.processor_id & PRID_COMP_MASK;
	desc->cpu_series = desc->cpuinfo.processor_id & PRID_SERIES_MASK;
	desc->cpu_product = desc->cpuinfo.processor_id & PRID_PRODUCT_MASK;

	/* Look up the vendor, and get its series table. */
	for (i = 0; i < nitems(cpu_vendors); i++) {
		if (vendor == cpu_vendors[i].vendor_id) {
			desc->cpu_vendor_name = cpu_vendors[i].vendor_name;
			table = cpu_vendors[i].series_table;
			break;
		}
	}

	if (table == NULL)
		return;

	for (i = 0; table[i].series_name != NULL; i++) {
		if (desc->cpu_series == table[i].series_id) {
			desc->cpu_series_name = table[i].series_name;
			break;
		}
	}
}

/*
 * Firmware exposes the CPU model as two 8-byte ASCII strings in IOCSR space:
 * the vendor at 0x10 and the part name at 0x20.  Only valid when
 * CPUCFG1.IOCSR is implemented; the caller falls back to the PRID series.
 */
static void
identify_cpu_model(u_int config1)
{
	uint64_t vendor, name;
	char vendor_str[sizeof(vendor) + 1];
	char name_str[sizeof(name) + 1];
	size_t len;

	cpu_model[0] = '\0';

	if ((config1 & CPUCFG1_IOCSR) == 0)
		return;

	vendor = iocsr_read64(LOONGARCH_IOCSR_VENDOR);
	name = iocsr_read64(LOONGARCH_IOCSR_CPUNAME);
	if (vendor == 0 || name == 0)
		return;

	memcpy(vendor_str, &vendor, sizeof(vendor));
	vendor_str[sizeof(vendor)] = '\0';
	memcpy(name_str, &name, sizeof(name));
	name_str[sizeof(name)] = '\0';

	/* Firmware pads these fields with spaces or NULs; strip both. */
	len = strnlen(vendor_str, sizeof(vendor_str) - 1);
	while (len > 0 && vendor_str[len - 1] == ' ')
		len--;
	vendor_str[len] = '\0';

	len = strnlen(name_str, sizeof(name_str) - 1);
	while (len > 0 && name_str[len - 1] == ' ')
		len--;
	name_str[len] = '\0';

	if (vendor_str[0] == '\0' || name_str[0] == '\0')
		return;

	snprintf(cpu_model, sizeof(cpu_model), "%s %s", vendor_str, name_str);
}

void
identify_cpu(u_int cpu)
{
	struct cpu_desc *desc = &cpu_desc[cpu];

	desc->cpuinfo.processor_id = read_cpucfg(LOONGARCH_CPUCFG0);
	desc->cpuinfo.arch = read_cpucfg(LOONGARCH_CPUCFG1);

	identify_cpu_ids(desc);
	identify_cpu_features(cpu, desc);

	update_global_capabilities(cpu, desc);

	/* hw.model is a machine property, taken from the boot CPU. */
	if (cpu == 0) {
		identify_cpu_model(desc->cpuinfo.arch);
		if (cpu_model[0] == '\0')
			snprintf(cpu_model, sizeof(cpu_model), "%s %s",
			    desc->cpu_vendor_name, desc->cpu_series_name);
	}
}

static const char *const cpu_feature_names[] = {
	[CPU_FEATURE_CPUCFG] = "CPUCFG",
	[CPU_FEATURE_LAM] = "LAM",
	[CPU_FEATURE_LAM_BH] = "LAM_BH",
	[CPU_FEATURE_LAMCAS] = "LAMCAS",
	[CPU_FEATURE_SCQ] = "SCQ",
	[CPU_FEATURE_UAL] = "UAL",
	[CPU_FEATURE_FPU] = "FPU",
	[CPU_FEATURE_LSX] = "LSX",
	[CPU_FEATURE_LASX] = "LASX",
	[CPU_FEATURE_CRC32] = "CRC32",
	[CPU_FEATURE_COMPLEX] = "COMPLEX",
	[CPU_FEATURE_CRYPTO] = "CRYPTO",
	[CPU_FEATURE_DIV32] = "DIV32",
	[CPU_FEATURE_LVZ] = "LVZ",
	[CPU_FEATURE_LBT_X86] = "LBT_X86",
	[CPU_FEATURE_LBT_ARM] = "LBT_ARM",
	[CPU_FEATURE_LBT_MIPS] = "LBT_MIPS",
	[CPU_FEATURE_TLB] = "TLB",
	[CPU_FEATURE_CSR] = "CSR",
	[CPU_FEATURE_IOCSR] = "IOCSR",
	[CPU_FEATURE_WATCH] = "WATCH",
	[CPU_FEATURE_VINT] = "VINT",
	[CPU_FEATURE_CSRIPI] = "CSRIPI",
	[CPU_FEATURE_EXTIOI] = "EXTIOI",
	[CPU_FEATURE_PREFETCH] = "PREFETCH",
	[CPU_FEATURE_PMP] = "PMP",
	[CPU_FEATURE_SCALEFREQ] = "SCALEFREQ",
	[CPU_FEATURE_FLATMODE] = "FLATMODE",
	[CPU_FEATURE_EIODECODE] = "EIODECODE",
	[CPU_FEATURE_GUESTID] = "GUESTID",
	[CPU_FEATURE_HYPERVISOR] = "HYPERVISOR",
	[CPU_FEATURE_PTW] = "PTW",
	[CPU_FEATURE_LSPW] = "LSPW",
	[CPU_FEATURE_MSGINT] = "MSGINT",
	[CPU_FEATURE_AVECINT] = "AVECINT",
	[CPU_FEATURE_REDIRECTINT] = "REDIRECTINT",
};

/* %b decodes 32 bits only, while options is 64 bits wide. */
static void
print_cpu_features(uint64_t options)
{
	struct sbuf *sb;
	const char *name;
	u_int i, printed;

	sb = sbuf_new_auto();
	sbuf_printf(sb, "  Features=0x%jx", (uintmax_t)options);
	for (i = 0, printed = 0; i < nitems(cpu_feature_names); i++) {
		name = cpu_feature_names[i];
		if (name == NULL || (options & (1ULL << i)) == 0)
			continue;
		sbuf_printf(sb, "%s%s", printed++ == 0 ? "<" : ",", name);
	}
	if (printed != 0)
		sbuf_putc(sb, '>');
	sbuf_finish(sb);
	printf("%s\n", sbuf_data(sb));
	sbuf_delete(sb);
}

void
printcpuinfo(u_int cpu)
{
	struct cpu_desc *desc;

	desc = &cpu_desc[cpu];

	/*
	 * Print the detail lines only when they differ from the previous CPU,
	 * so a machine with identical cores prints them once.
	 */
#define SHOULD_PRINT(_field)	\
    (cpu == 0 || desc[0]._field != desc[-1]._field)

	/* Always print the summary line. */
	printf("CPU %-3u: Model=%s Vendor=%s Series=%s\n", cpu,
	    cpu_model[0] != '\0' ? cpu_model : "Unknown",
	    desc->cpu_vendor_name, desc->cpu_series_name);

	if (SHOULD_PRINT(cpuinfo.options))
		print_cpu_features(desc->cpuinfo.options);

	if (SHOULD_PRINT(cpuinfo.hwcap)) {
		printf("  HWCAP=0x%b\n", desc->cpuinfo.hwcap,
		    "\020"
		    "\001CPUCFG" \
		    "\002LAM" \
		    "\003UAL" \
		    "\004FPU" \
		    "\005LSX" \
		    "\006LASX" \
		    "\007CRC32" \
		    "\010COMPLEX" \
		    "\011CRYPTO" \
		    "\012LVZ" \
		    "\013LBT_X86" \
		    "\014LBT_ARM" \
		    "\015LBT_MIPS" \
		    "\016PTW" \
		    "\017LSPW" \
		    "\020SCQ" \
		    "\021LAM_BH" \
		    "\022LAMCAS" \
		    "\023DIV32"
		    );
	}

#undef SHOULD_PRINT
}
