#!/bin/ksh -p
# SPDX-License-Identifier: CDDL-1.0
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# https://opensource.org/license/CDDL-1.0.
#

. $STF_SUITE/include/libtest.shlib

#
# DESCRIPTION:
#	Verify that the LoongArch LSX/LASX checksum implementations work and
#	produce results compatible with the other implementations.
#
# STRATEGY:
#	1. Select each available lsx/lasx checksum implementation.
#	2. Write data using each checksum algorithm and implementation.
#	3. Read the data back and compare it with the reference copy under each
#	   implementation.
#	4. Scrub the pool and verify there are no checksum errors.
#

verify_runnable "both"

typeset -a params=(FLETCHER_4_IMPL SHA256_IMPL SHA512_IMPL BLAKE3_IMPL)
typeset -a props=(fletcher4 sha256 sha512 blake3)
typeset -a impls=("" "" "" "")
typeset -a orig=("" "" "" "")
typeset -i found=0

function cleanup
{
	typeset -i i

	rm -f $TESTDIR/simd_* $TEST_BASE_DIR/simd_*.ref
	for ((i = 0; i < ${#params[*]}; i++)); do
		if [[ -n "${orig[i]}" ]]; then
			set_tunable64 ${params[i]} "${orig[i]}" || true
		fi
	done
}

log_assert "Verify LoongArch SIMD checksum implementations"
log_onexit cleanup

for ((i = 0; i < ${#params[*]}; i++)); do
	orig[i]=$(get_tunable ${params[i]} | \
	    sed -n 's/.*\[\([^]]*\)\].*/\1/p')
	list=$(get_tunable ${params[i]} | tr -d '[]')
	for impl in lsx lasx; do
		if [[ " $list " == *" $impl "* ]]; then
			impls[i]="${impls[i]} $impl"
			found=1
		fi
	done
done

if [[ $found -eq 0 ]]; then
	log_unsupported "No LoongArch SIMD checksum implementations available"
fi

for ((i = 0; i < ${#params[*]}; i++)); do
	param=${params[i]}
	prop=${props[i]}

	for impl in ${impls[i]}; do
		log_must set_tunable64 $param $impl
		log_must zfs set checksum=$prop $TESTPOOL/$TESTFS
		file=$TESTDIR/simd_${prop}_${impl}
		log_must file_write -o overwrite -f $file -b 131072 -c 8 -d R
		log_must cp $file $TEST_BASE_DIR/simd_${prop}_${impl}.ref
	done

	for impl in ${impls[i]}; do
		log_must set_tunable64 $param $impl
		for other in ${impls[i]}; do
			log_must cmp $TESTDIR/simd_${prop}_${other} \
			    $TEST_BASE_DIR/simd_${prop}_${other}.ref
		done
	done

	log_must zpool scrub $TESTPOOL
	log_must wait_scrubbed $TESTPOOL
	log_must eval "zpool status -x $TESTPOOL | grep -q 'is healthy'"
done

log_pass "LoongArch SIMD checksum implementations are compatible"
