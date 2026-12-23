/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/proc.h>

#include <machine/fpu.h>
#include <machine/pcb.h>

static MALLOC_DEFINE(M_FPUKERN_CTX, "fpukern_ctx",
    "Kernel FPU contexts");

struct fpu_kern_ctx {
#define	FPU_KERN_CTX_DUMMY	0x01
#define	FPU_KERN_CTX_INUSE	0x02
	uint32_t	flags;
};

struct fpu_kern_ctx *
fpu_kern_alloc_ctx(u_int flags)
{

	return (malloc(sizeof(struct fpu_kern_ctx), M_FPUKERN_CTX,
	    ((flags & FPU_KERN_NOWAIT) ? M_NOWAIT : M_WAITOK) | M_ZERO));
}

void
fpu_kern_free_ctx(struct fpu_kern_ctx *ctx)
{

	KASSERT((ctx->flags & FPU_KERN_CTX_INUSE) == 0,
	    ("free'ing inuse ctx"));
	free(ctx, M_FPUKERN_CTX);
}

void
fpu_kern_enter(struct thread *td, struct fpu_kern_ctx *ctx, u_int flags)
{
	struct pcb *pcb;

	pcb = td->td_pcb;
	KASSERT((flags & FPU_KERN_NOCTX) != 0 || ctx != NULL,
	    ("ctx is required when !FPU_KERN_NOCTX"));
	KASSERT(ctx == NULL || (ctx->flags & FPU_KERN_CTX_INUSE) == 0,
	    ("using inuse ctx"));
	KASSERT((pcb->pcb_fpflags & PCB_FP_NOSAVE) == 0,
	    ("recursive fpu_kern_enter while in PCB_FP_NOSAVE state"));

	if ((flags & FPU_KERN_NOCTX) != 0) {
		critical_enter();
		pcb->pcb_fpflags |= PCB_FP_NOSAVE;
		return;
	}

	if ((flags & FPU_KERN_KTHR) != 0 && is_fpu_kern_thread(0)) {
		ctx->flags = FPU_KERN_CTX_DUMMY | FPU_KERN_CTX_INUSE;
		return;
	}
	ctx->flags = FPU_KERN_CTX_INUSE;
}

int
fpu_kern_leave(struct thread *td, struct fpu_kern_ctx *ctx)
{
	struct pcb *pcb;

	pcb = td->td_pcb;

	if ((pcb->pcb_fpflags & PCB_FP_NOSAVE) != 0) {
		KASSERT(ctx == NULL,
		    ("non-null ctx after FPU_KERN_NOCTX"));
		CRITICAL_ASSERT(td);

		pcb->pcb_fpflags &= ~(uint64_t)PCB_FP_NOSAVE;
		critical_exit();
	} else {
		KASSERT(ctx != NULL,
		    ("ctx is required when !FPU_KERN_NOCTX"));
		KASSERT((ctx->flags & FPU_KERN_CTX_INUSE) != 0,
		    ("FPU context not inuse"));
		ctx->flags &= ~FPU_KERN_CTX_INUSE;
		if (is_fpu_kern_thread(0) &&
		    (ctx->flags & FPU_KERN_CTX_DUMMY) != 0)
			return (0);
		KASSERT((ctx->flags & FPU_KERN_CTX_DUMMY) == 0,
		    ("dummy ctx"));
	}

	return (0);
}

int
fpu_kern_thread(u_int flags __unused)
{
	struct pcb *pcb;

	KASSERT((curthread->td_pflags & TDP_KTHREAD) != 0,
	    ("Only kthread may use fpu_kern_thread"));
	pcb = curthread->td_pcb;
	KASSERT((pcb->pcb_fpflags & PCB_FP_KERN) == 0,
	    ("Thread already setup for kernel FPU"));
	pcb->pcb_fpflags |= PCB_FP_KERN;

	return (0);
}

int
is_fpu_kern_thread(u_int flags __unused)
{

	if ((curthread->td_pflags & TDP_KTHREAD) == 0)
		return (0);
	return ((curthread->td_pcb->pcb_fpflags & PCB_FP_KERN) != 0);
}
