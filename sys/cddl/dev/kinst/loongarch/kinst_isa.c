/*-
 * SPDX-License-Identifier: CDDL 1.0
 *
 * Copyright (c) 2026 BitMOE
 *
 * LoongArch kernel instruction tracing (kinst) ISA backend.  The layout is
 * modelled on the RISC-V implementation: a breakpoint is used both at the
 * patchpoint and after the copied instruction in the trampoline, because a
 * single LoongArch branch cannot encode an arbitrary far jump back.
 */

#include <sys/param.h>
#include <sys/dtrace.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/smp.h>
#include <cddl/dev/dtrace/dtrace_cddl.h>

#include <machine/frame.h>
#include <machine/trap.h>
#include <machine/loongarchreg.h>

#include "kinst.h"

DPCPU_DEFINE_STATIC(struct kinst_cpu_state, kinst_state);

#define	LA_BREAK_INSN		0x002a0000	/* break 0 */
#define	LA_B_MASK		0xfc000000
#define	LA_B_INSN		0x50000000	/* b */
#define	LA_BL_INSN		0x54000000	/* bl */
#define	LA_JIRL_MASK		0xfc000000
#define	LA_JIRL_INSN		0x4c000000	/* jirl */
#define	LA_PCADD_MASK		0xfe000000
#define	LA_PCADDU12I_INSN	0x1c000000
#define	LA_PCADDU18I_INSN	0x1e000000
#define	LA_PCALAU12I_INSN	0x1a000000

/* Extract the sign-extended 26-bit displacement of a b/bl instruction.
 * The immediate is split: bits[25:10] hold imm[15:0], bits[9:0] imm[25:16]. */
static int64_t
kinst_br_offset(uint32_t insn)
{
	int64_t off = ((insn >> 10) & 0xffff) | ((insn & 0x3ff) << 16);

	if (off & (1 << 25))
		off |= -(int64_t)(1 << 26);
	return (off << 2);
}

/* Extract the sign-extended 16-bit scaled offset of a jirl instruction. */
static int64_t
kinst_jirl_offset(uint32_t insn)
{
	int16_t off = (insn >> 10) & 0xffff;

	return ((int64_t)off << 2);
}

/* Sign-extend the 20-bit immediate of a pcaddu/pcalau instruction and
 * apply its scale: pcaddu18i shifts by 18, the others by 12. */
static int64_t
kinst_pcadd_offset(uint32_t insn, int scale)
{
	int64_t off = (insn >> 5) & 0xfffff;

	if (off & (1 << 19))
		off |= -(int64_t)(1 << 20);
	return (off << scale);
}

static int
kinst_regoff(int n)
{
	/* LoongArch register indices match the trapframe GPR order. */
	switch (n) {
	case 0:
		return (-1);	/* $zero */
	case 1:
		return (offsetof(struct trapframe, ra) / sizeof(register_t));
	case 2:
		return (offsetof(struct trapframe, tp) / sizeof(register_t));
	case 3:
		return (offsetof(struct trapframe, sp) / sizeof(register_t));
	case 4 ... 11:
		return (offsetof(struct trapframe, a[n - 4]) / sizeof(register_t));
	case 12 ... 20:
		return (offsetof(struct trapframe, t[n - 12]) / sizeof(register_t));
	case 21:
		return (offsetof(struct trapframe, r21) / sizeof(register_t));
	case 22:
		return (offsetof(struct trapframe, fp) / sizeof(register_t));
	case 23 ... 31:
		return (offsetof(struct trapframe, s[n - 23]) / sizeof(register_t));
	default:
		panic("%s: unhandled register index %d", __func__, n);
	}
}

/*
 * Emulate PC-relative instructions which cannot simply be copied to the
 * trampoline: b/bl, jirl and the pcaddu family.  Branch target calculation
 * is relative to the original patchpoint, not the trampoline.
 */
static int
kinst_emulate(struct trapframe *frame, const struct kinst_probe *kp)
{
	kinst_patchval_t instr = kp->kp_savedval;
	register_t prevpc;
	int rd, rj;
	int64_t target;
	int64_t off;
	register_t *regs = (register_t *)frame;
	int rjoff, rdoff;

	prevpc = (register_t)kp->kp_patchpoint;
	rj = (instr >> 5) & 0x1f;
	rd = instr & 0x1f;
	rjoff = kinst_regoff(rj);
	rdoff = kinst_regoff(rd);

	switch (instr & LA_B_MASK) {
	case LA_B_INSN:
	case LA_BL_INSN:
		off = kinst_br_offset(instr);
		if (rd != 0)
			regs[rdoff] = prevpc + INSN_SIZE;
		frame->tf_era = prevpc + off;
		return (LA_BREAK_INSN);
	case LA_JIRL_INSN:
		off = kinst_jirl_offset(instr);
		target = (rjoff < 0 ? 0 : regs[rjoff]) + off;
		if (rd != 0)
			regs[rdoff] = prevpc + INSN_SIZE;
		frame->tf_era = target;
		return (LA_BREAK_INSN);
	}

	switch (instr & LA_PCADD_MASK) {
	case LA_PCADDU12I_INSN:
	case LA_PCALAU12I_INSN:
		/* pcaddu12i/pcalau12i add to PC[63:12] aligned down. */
		off = kinst_pcadd_offset(instr, 12);
		if (rdoff >= 0)
			regs[rdoff] = (prevpc & ~((register_t)0xfff)) + off;
		frame->tf_era = prevpc + INSN_SIZE;
		return (LA_BREAK_INSN);
	case LA_PCADDU18I_INSN:
		/* pcaddu18i adds to PC[63:18] aligned down. */
		off = kinst_pcadd_offset(instr, 18);
		if (rdoff >= 0)
			regs[rdoff] = (prevpc & ~((register_t)0x3ffff)) + off;
		frame->tf_era = prevpc + INSN_SIZE;
		return (LA_BREAK_INSN);
	}

	/* Not PC-relative: should not be flagged for emulation. */
	frame->tf_era = prevpc + INSN_SIZE;
	return (LA_BREAK_INSN);
}

static int
kinst_jump_next_instr(struct trapframe *frame, const struct kinst_probe *kp)
{
	frame->tf_era = (register_t)((const uint8_t *)kp->kp_patchpoint +
	    kp->kp_md.instlen);
	return (LA_BREAK_INSN);
}

static void
kinst_trampoline_populate(struct kinst_probe *kp)
{
	static uint32_t brk = LA_BREAK_INSN;

	kinst_memcpy(kp->kp_tramp, &kp->kp_savedval, kp->kp_md.instlen);
	kinst_memcpy(&kp->kp_tramp[kp->kp_md.instlen], &brk, sizeof(brk));
	__asm __volatile("ibar 0" ::: "memory");
}

int
kinst_invop(uintptr_t addr, struct trapframe *frame, uintptr_t scratch)
{
	solaris_cpu_t *cpu;
	struct kinst_cpu_state *ks;
	const struct kinst_probe *kp;

	ks = DPCPU_PTR(kinst_state);

	/* Breakpoint at the end of a trampoline: resume after the patchpoint. */
	if (ks->state == KINST_PROBE_FIRED &&
	    addr == (uintptr_t)(ks->kp->kp_tramp + INSN_SIZE)) {
		if ((ks->status & CSR_PRMD_PIE) != 0)
			frame->tf_prmd |= CSR_PRMD_PIE;
		ks->state = KINST_PROBE_ARMED;
		return (kinst_jump_next_instr(frame, ks->kp));
	}

	LIST_FOREACH(kp, KINST_GETPROBE(addr), kp_hashnext) {
		if ((uintptr_t)kp->kp_patchpoint == addr)
			break;
	}
	if (kp == NULL)
		return (0);

	cpu = &solaris_cpu[curcpu];
	cpu->cpu_dtrace_caller = addr;
	dtrace_probe(kp->kp_id, 0, 0, 0, 0, 0);
	cpu->cpu_dtrace_caller = 0;

	if (kp->kp_md.emulate)
		return (kinst_emulate(frame, kp));

	ks->state = KINST_PROBE_FIRED;
	ks->kp = kp;
	ks->status = frame->tf_prmd;
	frame->tf_prmd &= ~CSR_PRMD_PIE;
	frame->tf_era = (register_t)kp->kp_tramp;

	return (LA_BREAK_INSN);
}

void
kinst_patch_tracepoint(struct kinst_probe *kp, kinst_patchval_t val)
{

	*kp->kp_patchpoint = val;
	__asm __volatile("ibar 0" ::: "memory");
}

static void
kinst_instr_dissect(struct kinst_probe *kp, int instrsize)
{
	kinst_patchval_t instr = kp->kp_savedval;
	struct kinst_probe_md *kpmd;

	kpmd = &kp->kp_md;
	kpmd->instlen = instrsize;
	kpmd->emulate = false;

	/* PC-relative instructions must be emulated at the original PC. */
	switch (instr & LA_B_MASK) {
	case LA_B_INSN:
	case LA_BL_INSN:
	case LA_JIRL_INSN:
		kpmd->emulate = true;
		break;
	}
	switch (instr & LA_PCADD_MASK) {
	case LA_PCADDU12I_INSN:
	case LA_PCALAU12I_INSN:
	case LA_PCADDU18I_INSN:
		kpmd->emulate = true;
		break;
	}

	if (!kpmd->emulate)
		kinst_trampoline_populate(kp);
}

static bool
kinst_instr_system(kinst_patchval_t instr)
{

	/* break, syscall and the CSR access family must not be traced. */
	return (instr == LA_BREAK_INSN || (instr & 0xff000000) == 0x04000000 ||
	    (instr & 0xffff8000) == 0x002b0000);
}

static bool
kinst_instr_llsc(kinst_patchval_t instr)
{
	uint32_t op = instr & 0xff000000;

	/* Do not instrument inside an ll/sc sequence. */
	return (op == 0x20000000 || op == 0x21000000 ||
	    op == 0x22000000 || op == 0x23000000);
}

int
kinst_make_probe(linker_file_t lf, int symindx, linker_symval_t *symval,
    void *opaque)
{
	struct kinst_probe *kp;
	dtrace_kinst_probedesc_t *pd;
	const char *func;
	kinst_patchval_t v;
	uint8_t *instr, *limit;
	int off, n;

	pd = opaque;
	func = symval->name;

	if (kinst_excluded(func) || strcmp(func, pd->kpd_func) != 0)
		return (0);

	instr = (uint8_t *)symval->value;
	limit = (uint8_t *)(symval->value + symval->size);
	if (instr >= limit)
		return (0);

	n = 0;
	while (instr + INSN_SIZE <= limit) {
		off = (int)(instr - (uint8_t *)symval->value);
		/* Use memcpy to avoid unaligned word access. */
		memcpy(&v, instr, sizeof(v));

		if (kinst_instr_system(v) || kinst_instr_llsc(v))
			goto cont;
		if (pd->kpd_off != -1 && off != pd->kpd_off)
			goto cont;

		/* Prevent duplicate probes for the same patchpoint. */
		LIST_FOREACH(kp, KINST_GETPROBE(instr), kp_hashnext) {
			if (strcmp(kp->kp_func, func) == 0 &&
			    strtol(kp->kp_name, NULL, 10) == off)
				return (0);
		}
		if (++n > KINST_PROBETAB_MAX)
			return (ENOMEM);

		kp = malloc(sizeof (struct kinst_probe), M_KINST,
		    M_WAITOK | M_ZERO);
		kp->kp_func = func;
		snprintf(kp->kp_name, sizeof(kp->kp_name), "%d", off);
		kp->kp_patchpoint = (kinst_patchval_t *)instr;
		kp->kp_savedval = v;
		kp->kp_patchval = KINST_PATCHVAL;
		if ((kp->kp_tramp = kinst_trampoline_alloc(M_WAITOK)) == NULL)
			return (ENOMEM);

		kinst_instr_dissect(kp, INSN_SIZE);
		kinst_probe_create(kp, lf);
cont:
		instr += INSN_SIZE;
	}

	return (0);
}

int
kinst_md_init(void)
{
	struct kinst_cpu_state *ks;
	int cpu;

	CPU_FOREACH(cpu) {
		ks = DPCPU_PTR(kinst_state);
		ks->state = KINST_PROBE_ARMED;
	}

	return (0);
}

void
kinst_md_deinit(void)
{
}

bool
kinst_md_excluded(const char *func)
{

	/* Avoid recursion through the trap path. */
	return (strcmp(func, "cpu_exception_handler") == 0 ||
	    strcmp(func, "trap") == 0);
}
