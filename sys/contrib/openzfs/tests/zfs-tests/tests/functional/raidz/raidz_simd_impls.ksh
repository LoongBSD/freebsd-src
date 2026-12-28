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
#	Verify RAIDZ parity generation and reconstruction with the LoongArch
#	LSX/LASX implementations.
#
# STRATEGY:
#	1. Create a raidz1 pool on file vdevs.
#	2. Write files with each available lsx/lasx implementation selected.
#	3. Read all files back and force reconstruction by offlining a vdev.
#	4. Scrub the pool and verify there are no checksum errors.
#

verify_runnable "both"

POOL=$TESTPOOL
DIR=$TEST_BASE_DIR/raidz_simd_impls
MNT=$TEST_BASE_DIR/raidz_simd_mnt
impls=""
orig=""

function cleanup
{
	if poolexists $POOL; then
		log_must zpool destroy -f $POOL
	fi
	if [[ -n "$orig" ]]; then
		set_tunable64 VDEV_RAIDZ_IMPL "$orig" || true
	fi
	rm -rf $DIR $MNT
	rm -f $TEST_BASE_DIR/raidz_simd_*.ref
}

log_assert "Verify LoongArch SIMD RAIDZ implementations"
log_onexit cleanup

orig=$(get_tunable VDEV_RAIDZ_IMPL | \
    sed -n 's/.*\[\([^]]*\)\].*/\1/p')
list=$(get_tunable VDEV_RAIDZ_IMPL | tr -d '[]')
for impl in lsx lasx; do
	if [[ " $list " == *" $impl "* ]]; then
		impls="$impls $impl"
	fi
done

if [[ -z "$impls" ]]; then
	log_unsupported "No LoongArch SIMD RAIDZ implementations available"
fi

log_must mkdir -p $DIR $MNT
log_must truncate -s 128M $DIR/vdev.0 $DIR/vdev.1 $DIR/vdev.2 $DIR/vdev.3
log_must zpool create -f -m $MNT $POOL raidz1 \
    $DIR/vdev.0 $DIR/vdev.1 $DIR/vdev.2 $DIR/vdev.3

for impl in $impls; do
	file=$MNT/file_$impl
	log_must set_tunable64 VDEV_RAIDZ_IMPL $impl
	log_must file_write -o overwrite -f $file -b 131072 -c 32 -d R
	log_must cp $file $TEST_BASE_DIR/raidz_simd_$impl.ref
done

for impl in $impls; do
	log_must set_tunable64 VDEV_RAIDZ_IMPL $impl
	for other in $impls; do
		log_must cmp $MNT/file_$other \
		    $TEST_BASE_DIR/raidz_simd_$other.ref
	done

	log_must zpool offline $POOL $DIR/vdev.0
	log_must cmp $MNT/file_$impl $TEST_BASE_DIR/raidz_simd_$impl.ref
	log_must zpool online $POOL $DIR/vdev.0
	log_must zpool clear $POOL

	log_must zpool scrub $POOL
	log_must wait_scrubbed $POOL
	log_must eval "zpool status -x $POOL | grep -q 'is healthy'"
done

log_pass "LoongArch SIMD RAIDZ implementations are compatible"
