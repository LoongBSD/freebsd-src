/*-
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/efi.h>
#include <sys/errno.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/proc.h>

#include <vm/vm.h>
#include <vm/vm_extern.h>
#include <vm/vm_page.h>

#include <machine/atomic.h>
#include <machine/cpufunc.h>
#include <machine/efi.h>
#include <machine/loongarchreg.h>
#include <machine/pte.h>
#include <machine/tlb.h>
#include <machine/vmparam.h>

static MALLOC_DEFINE(M_EFI_PT, "efi_pt", "EFI identity page tables");

#define	EFI_ASID		0
#define	EFI_L0_INDEX(va)	(((va) >> L0_SHIFT) & L0_ADDR_MASK)
#define	EFI_L1_INDEX(va)	(((va) >> L1_SHIFT) & Ln_ADDR_MASK)
#define	EFI_L2_INDEX(va)	(((va) >> L2_SHIFT) & Ln_ADDR_MASK)
#define	EFI_L3_INDEX(va)	(((va) >> L3_SHIFT) & Ln_ADDR_MASK)

struct efi_pt_page {
	vm_page_t		m;
	struct efi_pt_page	*next;
};

static struct efi_pt_page *efi_pt_pages;
static vm_paddr_t efi_sentinel_phys;
static vm_paddr_t efi_pgdl_phys;
static uint64_t efi_saved_asid;
static uint64_t efi_saved_pgdl;

static vm_paddr_t
efi_alloc_pt_page(void)
{
	struct efi_pt_page *p;
	vm_page_t m;

	p = malloc(sizeof(*p), M_EFI_PT, M_WAITOK | M_ZERO);
	m = vm_page_alloc_noobj(VM_ALLOC_WAITOK | VM_ALLOC_WIRED);
	if (m == NULL) {
		free(p, M_EFI_PT);
		return (0);
	}
	p->m = m;
	p->next = efi_pt_pages;
	efi_pt_pages = p;
	return (VM_PAGE_TO_PHYS(m));
}

static void
efi_init_pt_page(vm_paddr_t pa, vm_paddr_t val)
{
	uint64_t *pt;
	u_int i;

	pt = (uint64_t *)PHYS_TO_DMAP(pa);
	for (i = 0; i < Ln_ENTRIES; i++)
		pt[i] = val;
}

static int
efi_map_page(vm_offset_t va, vm_paddr_t pa, pt_entry_t flags)
{
	pd_entry_t *l0, *l1, *l2;
	pt_entry_t *l3;
	vm_paddr_t child;
	u_int idx;

	l0 = (pd_entry_t *)PHYS_TO_DMAP(efi_pgdl_phys);
	idx = EFI_L0_INDEX(va);
	if (l0[idx] == efi_sentinel_phys) {
		child = efi_alloc_pt_page();
		if (child == 0)
			return (-1);
		efi_init_pt_page(child, efi_sentinel_phys);
		l0[idx] = child;
	}

	l1 = (pd_entry_t *)PHYS_TO_DMAP(l0[idx]);
	idx = EFI_L1_INDEX(va);
	if (l1[idx] == efi_sentinel_phys) {
		child = efi_alloc_pt_page();
		if (child == 0)
			return (-1);
		efi_init_pt_page(child, efi_sentinel_phys);
		l1[idx] = child;
	}

	l2 = (pd_entry_t *)PHYS_TO_DMAP(l1[idx]);
	idx = EFI_L2_INDEX(va);
	if (l2[idx] == efi_sentinel_phys) {
		child = efi_alloc_pt_page();
		if (child == 0)
			return (-1);
		efi_init_pt_page(child, efi_sentinel_phys);
		l2[idx] = child;
	}

	l3 = (pt_entry_t *)PHYS_TO_DMAP(l2[idx]);
	idx = EFI_L3_INDEX(va);
	if ((l3[idx] & PTE_P) != 0) {
		if (l3[idx] != (pa | flags))
			return (-1);
		return (0);
	}
	l3[idx] = pa | flags;
	return (0);
}

static pt_entry_t
efi_memattr_bits(uint64_t attr)
{

	if ((attr & EFI_MD_ATTR_UC) != 0)
		return (PTE_SUC);
	if ((attr & EFI_MD_ATTR_WC) != 0)
		return (PTE_WUC);
	return (PTE_CC);
}

void *
efi_phys_to_kva(vm_paddr_t paddr)
{

	if (!PHYS_IN_DMAP(paddr))
		return (NULL);
	return (PHYS_TO_DMAP(paddr));
}

bool
efi_create_1t1_map(struct efi_md *map, int ndesc, int descsz)
{
	struct efi_md *p;
	vm_paddr_t end, pa, pages;
	pt_entry_t flags;
	int i;

	efi_destroy_1t1_map();

	efi_sentinel_phys = efi_alloc_pt_page();
	if (efi_sentinel_phys == 0)
		return (false);
	efi_init_pt_page(efi_sentinel_phys, efi_sentinel_phys);

	efi_pgdl_phys = efi_alloc_pt_page();
	if (efi_pgdl_phys == 0) {
		efi_destroy_1t1_map();
		return (false);
	}
	efi_init_pt_page(efi_pgdl_phys, efi_sentinel_phys);

	for (i = 0, p = map; i < ndesc; i++,
	    p = efi_next_descriptor(p, descsz)) {
		if ((p->md_attr & EFI_MD_ATTR_RT) == 0)
			continue;
		if ((p->md_phys & (PAGE_SIZE - 1)) != 0) {
			if (bootverbose)
				printf("EFI Runtime entry %d is not aligned\n", i);
			goto fail;
		}
		if (p->md_virt != 0 && p->md_virt != p->md_phys) {
			if (bootverbose)
				printf("EFI Runtime entry %d is mapped\n", i);
			goto fail;
		}
		pages = p->md_pages << EFI_PAGE_SHIFT;
		if ((pages >> EFI_PAGE_SHIFT) != p->md_pages) {
			if (bootverbose)
				printf("EFI Runtime entry %d is too large\n", i);
			goto fail;
		}
		end = p->md_phys + pages;
		if (end < p->md_phys || end >= VM_MAX_USER_ADDRESS) {
			printf("EFI Runtime entry %d is not in mappable for RT:"
			    "base %#016jx %#jx pages\n", i,
			    (uintmax_t)p->md_phys,
			    (uintmax_t)p->md_pages);
			goto fail;
		}
		flags = PTE_K | PTE_V | PTE_D | PTE_W | PTE_P |
		    efi_memattr_bits(p->md_attr);
		if ((p->md_attr & EFI_MD_ATTR_XP) != 0)
			flags |= PTE_NX;
		for (pa = p->md_phys; pa < end; pa += PAGE_SIZE) {
			if (efi_map_page(pa, pa, flags) != 0)
				goto fail;
		}
	}

	c_sync();
	return (true);

fail:
	efi_destroy_1t1_map();
	return (false);
}

void
efi_destroy_1t1_map(void)
{
	struct efi_pt_page *p;

	invtlb(INVTLB_GFALSE_AND_ASID, EFI_ASID, 0);
	while ((p = efi_pt_pages) != NULL) {
		efi_pt_pages = p->next;
		vm_page_unwire_noq(p->m);
		vm_page_free(p->m);
		free(p, M_EFI_PT);
	}
	efi_pgdl_phys = 0;
	efi_sentinel_phys = 0;
}

int
efi_arch_enter(void)
{

	CRITICAL_ASSERT(curthread);
	if (efi_pgdl_phys == 0)
		return (ENXIO);

	curthread->td_md.md_efirt_dis_pf = vm_fault_disable_pagefaults();
	efi_saved_pgdl = la_csr_read64(LA_CSR_PGDL);
	efi_saved_asid = la_csr_read64(LA_CSR_ASID) & LA_CSR_ASID_ASID;

	c_sync();
	la_csr_write64(efi_pgdl_phys, LA_CSR_PGDL);
	la_csr_write64(EFI_ASID, LA_CSR_ASID);
	invtlb(INVTLB_GFALSE_AND_ASID, EFI_ASID, 0);

	return (0);
}

void
efi_arch_leave(void)
{

	la_csr_write64(efi_saved_pgdl, LA_CSR_PGDL);
	la_csr_write64(efi_saved_asid, LA_CSR_ASID);
	invtlb(INVTLB_GFALSE_AND_ASID, EFI_ASID, 0);
	vm_fault_enable_pagefaults(curthread->td_md.md_efirt_dis_pf);
}
