/*-
 * SPDX-License-Identifier: CDDL 1.0
 *
 * LoongArch has no compressed instruction set: every instruction is 4
 * bytes wide.  The low two bits of a valid instruction word are always 0,
 * but unlike RISC-V they do not encode a variable instruction length.
 */

#include <sys/types.h>
#include <sys/dtrace.h>

#include <machine/loongarchreg.h>

int
dtrace_instr_size(uint8_t *instr __unused)
{

	return (INSN_SIZE);
}
