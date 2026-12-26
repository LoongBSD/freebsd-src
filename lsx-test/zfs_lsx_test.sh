#!/bin/sh
#
# LoongArch OpenZFS fletcher4/RAIDZ/BLAKE3 LSX/LASX 与 SHA256/SHA512
# 实现测试脚本。
# 在 FreeBSD 上以 root 执行，运行前需加载重新编译后的 zfs 模块。
#
# fletcher4 与 RAIDZ 显式测试 lsx/lasx；若 zfs 模块注册了 lasx，
# 还会执行 LASX 交叉读写、重建和组合测试。
# BLAKE3 使用 checksum=blake3 数据集测试 generic 与 lsx/lasx 交叉读写。
#
# 关于 ZFS SHA256/SHA512 的说明：
# LoongArch（3A6000）没有 SHA-2 硬件扩展。
# sha256_loongarch_lsx.c / sha512_loongarch_lsx.c 使用 LSX 向量化
# 消息调度（实现名为 lsx），压缩轮仍为标量串行。
# sha256_loongarch_lasx.c / sha512_loongarch_lasx.c 使用 LASX 向量化
# 消息调度（实现名为 lasx），仅在以支持 LASX 的 CPUTYPE（如 la664）
# 构建内核和模块时编入。
# 可用以下命令对比各实现的基准测试结果：
#   sysctl kstat.zfs.misc.chksum_bench
# 如果没有可测量的收益，应删除对应实现及其分发和构建接线，
# 继续使用 generic 实现。
#

set -u

WORKDIR=""
POOLS=""
ORIG_FLETCHER=""
ORIG_RAIDZ=""
ORIG_SHA256=""
ORIG_SHA512=""
ORIG_BLAKE3=""
FAILURES=0
PASSES=0
FINISHED=0
VDEV_SIZE_MB=128
DATA_SIZE_MB=8

log() {
	printf '%s\n' "$*"
}

ok() {
	PASSES=$((PASSES + 1))
	printf 'PASS: %s\n' "$*"
}

fail() {
	FAILURES=$((FAILURES + 1))
	printf 'FAIL: %s\n' "$*" >&2
}

die() {
	fail "$*"
	exit 1
}

cleanup() {
	rc=$?
	trap - EXIT INT TERM

	for p in $POOLS; do
		if zpool list -H -o name "$p" >/dev/null 2>&1; then
			zpool destroy -f "$p" >/dev/null 2>&1 || true
		fi
	done
	if [ -n "${ORIG_FLETCHER:-}" ]; then
		sysctl "vfs.zfs.fletcher_4_impl=${ORIG_FLETCHER}" \
		    >/dev/null 2>&1 || true
	fi
	if [ -n "${ORIG_RAIDZ:-}" ]; then
		sysctl "vfs.zfs.vdev.raidz_impl=${ORIG_RAIDZ}" \
		    >/dev/null 2>&1 || true
	fi
	if [ -n "${ORIG_SHA256:-}" ]; then
		sysctl "vfs.zfs.sha256_impl=${ORIG_SHA256}" \
		    >/dev/null 2>&1 || true
	fi
	if [ -n "${ORIG_SHA512:-}" ]; then
		sysctl "vfs.zfs.sha512_impl=${ORIG_SHA512}" \
		    >/dev/null 2>&1 || true
	fi
	if [ -n "${ORIG_BLAKE3:-}" ]; then
		sysctl "vfs.zfs.blake3_impl=${ORIG_BLAKE3}" \
		    >/dev/null 2>&1 || true
	fi
	if [ -n "$WORKDIR" ] && [ -d "$WORKDIR" ]; then
		case "$WORKDIR" in
		/var/tmp/zfs_lsx_test.*)
			rm -rf "$WORKDIR"
			;;
		esac
	fi

	if [ "$FINISHED" -ne 1 ]; then
		echo "FAILED: script did not complete normally (exit $rc)" >&2
		exit 1
	fi
	if [ "$FAILURES" -gt 0 ]; then
		echo "FAILED: $FAILURES failure(s), $PASSES pass(es)" >&2
		exit 1
	fi
	echo "ALL PASSED: $PASSES test(s)"
	exit "$rc"
}

trap cleanup EXIT INT TERM

need_cmd() {
	command -v "$1" >/dev/null 2>&1 ||
	    die "required command not found: $1"
}

hash_file() {
	if command -v sha256 >/dev/null 2>&1; then
		sha256 -q "$1"
	else
		sha256sum "$1" | awk '{ print $1 }'
	fi
}

get_selected_impl() {
	sysctl -n "$1" 2>/dev/null |
	    sed -n 's/.*\[\([^]]*\)\].*/\1/p'
}

has_impl() {
	sysctl -n "$1" 2>/dev/null | grep -q "$2"
}

set_impl() {
	_name=$1
	_val=$2
	if ! sysctl "${_name}=${_val}" >/dev/null 2>&1; then
		fail "cannot set ${_name}=${_val}"
		return 1
	fi
	_sel=$(get_selected_impl "$_name")
	if [ "$_sel" != "$_val" ]; then
		# fletcher_4_impl_get() does not list "cycle" in its output.
		if [ "$_val" = cycle ] && [ -z "$_sel" ]; then
			return 0
		fi
		fail "${_name}: selected [$_sel], expected [$_val]"
		return 1
	fi
	return 0
}

verify_file() {
	_file=$1
	_expect=$2
	_out="$WORKDIR/read.out"

	rm -f "$_out"
	if ! dd if="$_file" of="$_out" bs=1M >/dev/null 2>&1; then
		fail "read failed: $_file"
		return 1
	fi
	_got=$(hash_file "$_out")
	rm -f "$_out"
	if [ "$_got" != "$_expect" ]; then
		fail "hash mismatch: $_file (got $_got, expected $_expect)"
		return 1
	fi
	return 0
}

wait_healthy() {
	_pool=$1
	_i=0
	while ! zpool status -x "$_pool" 2>/dev/null | grep -q "is healthy"; do
		_i=$((_i + 1))
		if [ "$_i" -gt 60 ]; then
			fail "$_pool: not healthy"
			zpool status "$_pool"
			return 1
		fi
		sleep 1
	done
	return 0
}

wait_scrub() {
	_pool=$1

	if ! zpool scrub "$_pool" >/dev/null 2>&1; then
		fail "$_pool: cannot start scrub"
		return 1
	fi
	_i=0
	while zpool status "$_pool" 2>/dev/null | grep -q "scrub in progress"; do
		_i=$((_i + 1))
		if [ "$_i" -gt 120 ]; then
			fail "$_pool: scrub timeout"
			return 1
		fi
		sleep 1
	done
	if ! wait_healthy "$_pool"; then
		fail "$_pool: unhealthy after scrub"
		return 1
	fi
	return 0
}

reimport_pool() {
	_pool=$1
	if ! zpool export "$_pool" >/dev/null 2>&1; then
		fail "$_pool: export failed"
		return 1
	fi
	if ! zpool import -f -d "$WORKDIR" "$_pool" >/dev/null 2>&1; then
		fail "$_pool: import failed"
		return 1
	fi
	return 0
}

make_vdev_file() {
	truncate -s "${VDEV_SIZE_MB}M" "$1" ||
	    die "cannot create $1"
}

write_random() {
	dd if=/dev/urandom of="$1" bs=1M count="$2" >/dev/null 2>&1
}

check_impl_presence() {
	_param=$1
	_impl=$2
	if ! sysctl -n "$_param" >/dev/null 2>&1; then
		die "missing sysctl $_param (correct zfs module loaded?)"
	fi
	if sysctl -n "$_param" | grep -q "$_impl"; then
		ok "$_param lists $_impl: $(sysctl -n "$_param")"
		return 0
	fi
	fail "$_param does not list $_impl: $(sysctl -n "$_param")"
	return 1
}

fletcher4_impl_tests() {
	_pool=$1
	_impl=$2
	_tag=$3
	_f512=$4
	_f4k=$5
	_f128k=$6

	# impl writes, scalar verifies.
	set_impl vfs.zfs.fletcher_4_impl "$_impl" || return 1
	write_random "$_f512" 2 || die "write $_tag rs512 failed"
	write_random "$_f4k" 2 || die "write $_tag rs4k failed"
	write_random "$_f128k" 2 || die "write $_tag rs128k failed"
	_h512=$(hash_file "$_f512")
	_h4k=$(hash_file "$_f4k")
	_h128k=$(hash_file "$_f128k")
	sync
	reimport_pool "$_pool" || return 1
	set_impl vfs.zfs.fletcher_4_impl scalar || return 1
	verify_file "$_f512" "$_h512" &&
	    ok "fletcher scalar read of $_tag-written rs512 data"
	verify_file "$_f4k" "$_h4k" &&
	    ok "fletcher scalar read of $_tag-written rs4k data"
	verify_file "$_f128k" "$_h128k" &&
	    ok "fletcher scalar read of $_tag-written rs128k data"
	wait_scrub "$_pool" && ok "fletcher scrub after $_tag writes"

	# Scalar writes, impl verifies.
	set_impl vfs.zfs.fletcher_4_impl scalar || return 1
	write_random "$_f512" 2 || die "write scalar rs512 failed"
	write_random "$_f4k" 2 || die "write scalar rs4k failed"
	write_random "$_f128k" 2 || die "write scalar rs128k failed"
	_h512=$(hash_file "$_f512")
	_h4k=$(hash_file "$_f4k")
	_h128k=$(hash_file "$_f128k")
	sync
	reimport_pool "$_pool" || return 1
	set_impl vfs.zfs.fletcher_4_impl "$_impl" || return 1
	verify_file "$_f512" "$_h512" &&
	    ok "fletcher $_tag read of scalar-written rs512 data"
	verify_file "$_f4k" "$_h4k" &&
	    ok "fletcher $_tag read of scalar-written rs4k data"
	verify_file "$_f128k" "$_h128k" &&
	    ok "fletcher $_tag read of scalar-written rs128k data"
	wait_scrub "$_pool" && ok "fletcher scrub after scalar writes"
	return 0
}

fletcher_4_tests() {
	_pool="lsx_f_$$"
	_img="$WORKDIR/fletcher.img"
	_mnt="$WORKDIR/mnt_f"
	_d512="$_mnt/rs512"
	_d4k="$_mnt/rs4k"
	_d128k="$_mnt/rs128k"
	_f512="$_d512/data.bin"
	_f4k="$_d4k/data.bin"
	_f128k="$_d128k/data.bin"

	log
	log "=== fletcher4 tests ==="
	make_vdev_file "$_img"
	mkdir -p "$_mnt"
	if ! zpool create -f -o ashift=12 -O checksum=fletcher4 \
	    -O primarycache=metadata -m "$_mnt" "$_pool" "$_img"; then
		fail "cannot create fletcher pool"
		return 1
	fi
	POOLS="$POOLS $_pool"
	mkdir -p "$_d512" "$_d4k" "$_d128k"

	zfs create -o recordsize=512 -o mountpoint="$_d512" "$_pool/rs512" ||
	    die "cannot create rs512 dataset"
	zfs create -o recordsize=4k -o mountpoint="$_d4k" "$_pool/rs4k" ||
	    die "cannot create rs4k dataset"
	zfs create -o recordsize=128k -o mountpoint="$_d128k" "$_pool/rs128k" ||
	    die "cannot create rs128k dataset"

	fletcher4_impl_tests "$_pool" lsx LSX \
	    "$_f512" "$_f4k" "$_f128k" || return 1
	if has_impl vfs.zfs.fletcher_4_impl lasx; then
		fletcher4_impl_tests "$_pool" lasx LASX \
		    "$_f512" "$_f4k" "$_f128k" || return 1
	else
		log "SKIP: fletcher4 lasx not registered"
	fi

	# Cycle through every supported implementation.
	_h_cyc512=$(hash_file "$_f512")
	_h_cyc4k=$(hash_file "$_f4k")
	_h_cyc128k=$(hash_file "$_f128k")
	set_impl vfs.zfs.fletcher_4_impl cycle || return 1
	_i=0
	while [ "$_i" -lt 5 ]; do
		verify_file "$_f512" "$_h_cyc512" ||
		    fail "cycle read rs512 iteration $_i"
		verify_file "$_f4k" "$_h_cyc4k" ||
		    fail "cycle read rs4k iteration $_i"
		verify_file "$_f128k" "$_h_cyc128k" ||
		    fail "cycle read rs128k iteration $_i"
		_i=$((_i + 1))
	done
	ok "fletcher cycle-mode reads"
	write_random "$_f128k" 2 || die "cycle write failed"
	_h_cycle=$(hash_file "$_f128k")
	sync
	reimport_pool "$_pool" || return 1
	set_impl vfs.zfs.fletcher_4_impl scalar || return 1
	verify_file "$_f128k" "$_h_cycle" &&
	    ok "fletcher scalar read of cycle-written data"
	wait_scrub "$_pool" && ok "fletcher scrub after cycle writes"

	return 0
}

offline_case() {
	_pool=$1
	_file=$2
	_expect=$3
	_label=$4
	shift 4

	_offlined=""
	for _v in "$@"; do
		if ! zpool offline "$_pool" "$_v" >/dev/null 2>&1; then
			fail "$_pool: $_label: cannot offline $_v"
			for _ov in $_offlined; do
				zpool online "$_pool" "$_ov" \
				    >/dev/null 2>&1 || true
			done
			return 1
		fi
		_offlined="$_offlined $_v"
	done

	verify_file "$_file" "$_expect" &&
	    ok "$_pool: $_label reconstruction"

	for _v in $_offlined; do
		zpool online "$_pool" "$_v" >/dev/null 2>&1 || true
	done
	wait_healthy "$_pool" || return 1
	return 0
}

# Create one raidz pool and write a data file. Sets global RZ_MNT/RZ_FILE.
create_raidz_pool() {
	_pool=$1
	_parity=$2
	shift 2
	_mnt="$WORKDIR/mnt_$_pool"
	mkdir -p "$_mnt"
	if ! zpool create -f -o ashift=12 -O checksum=fletcher4 \
	    -O primarycache=metadata -m "$_mnt" "$_pool" "raidz$_parity" "$@"; then
		fail "cannot create raidz$_parity pool $_pool"
		return 1
	fi
	POOLS="$POOLS $_pool"
	RZ_MNT="$_mnt"
	RZ_FILE="$_mnt/data.bin"
	write_random "$RZ_FILE" "$DATA_SIZE_MB" ||
	    die "write to $RZ_FILE failed"
	RZ_HASH=$(hash_file "$RZ_FILE")
	sync
	reimport_pool "$_pool" || return 1
	verify_file "$RZ_FILE" "$RZ_HASH" &&
	    ok "$_pool: baseline read"
	return 0
}


impl_cross_tests() {
	_x_pool=$1
	_x_param=$2
	_x_impl=$3
	_x_file=$4
	_x_tag=$5

	set_impl "$_x_param" "$_x_impl" || return 1
	write_random "$_x_file" 2 || die "$_x_tag $_x_impl write failed"
	_x_h1=$(hash_file "$_x_file")
	sync
	reimport_pool "$_x_pool" || return 1
	set_impl "$_x_param" generic || return 1
	verify_file "$_x_file" "$_x_h1" &&
	    ok "$_x_tag generic read of $_x_impl-written data"
	wait_scrub "$_x_pool" && ok "$_x_tag scrub after $_x_impl writes"

	set_impl "$_x_param" generic || return 1
	write_random "$_x_file" 2 || die "$_x_tag generic write failed"
	_x_h2=$(hash_file "$_x_file")
	sync
	reimport_pool "$_x_pool" || return 1
	set_impl "$_x_param" "$_x_impl" || return 1
	verify_file "$_x_file" "$_x_h2" &&
	    ok "$_x_tag $_x_impl read of generic-written data"
	wait_scrub "$_x_pool" && ok "$_x_tag scrub after generic writes"

	set_impl "$_x_param" cycle || return 1
	_x_i=0
	while [ "$_x_i" -lt 4 ]; do
		verify_file "$_x_file" "$_x_h2" ||
		    fail "$_x_tag cycle read iteration $_x_i"
		_x_i=$((_x_i + 1))
	done
	ok "$_x_tag cycle-mode reads"
	write_random "$_x_file" 2 || die "$_x_tag cycle write failed"
	_x_h3=$(hash_file "$_x_file")
	sync
	reimport_pool "$_x_pool" || return 1
	set_impl "$_x_param" generic || return 1
	verify_file "$_x_file" "$_x_h3" &&
	    ok "$_x_tag generic read of cycle-written data"
	wait_scrub "$_x_pool" && ok "$_x_tag scrub after cycle writes"
	return 0
}

sha256_tests() {
	_pool="lsx_f_$$"
	_mnt="$WORKDIR/mnt_f/sha256"
	_file="$_mnt/data.bin"

	log
	log "=== sha256 tests ==="
	check_impl_presence vfs.zfs.sha256_impl lsx || return 1
	mkdir -p "$_mnt"
	if ! zfs create -o checksum=sha256 -o recordsize=128k \
	    -o mountpoint="$_mnt" "$_pool/sha256"; then
		fail "cannot create sha256 dataset"
		return 1
	fi

	impl_cross_tests "$_pool" vfs.zfs.sha256_impl lsx \
	    "$_file" "sha256-lsx" || return 1
	if has_impl vfs.zfs.sha256_impl lasx; then
		impl_cross_tests "$_pool" vfs.zfs.sha256_impl lasx \
		    "$_file" "sha256-lasx" || return 1
	else
		log "SKIP: sha256 lasx not registered"
	fi
	return 0
}

sha512_tests() {
	_pool="lsx_f_$$"
	_mnt="$WORKDIR/mnt_f/sha512"
	_file="$_mnt/data.bin"

	log
	log "=== sha512 tests ==="
	check_impl_presence vfs.zfs.sha512_impl lsx || return 1
	mkdir -p "$_mnt"
	if ! zfs create -o checksum=sha512 -o recordsize=128k \
	    -o mountpoint="$_mnt" "$_pool/sha512"; then
		fail "cannot create sha512 dataset"
		return 1
	fi

	impl_cross_tests "$_pool" vfs.zfs.sha512_impl lsx \
	    "$_file" "sha512-lsx" || return 1
	if has_impl vfs.zfs.sha512_impl lasx; then
		impl_cross_tests "$_pool" vfs.zfs.sha512_impl lasx \
		    "$_file" "sha512-lasx" || return 1
	else
		log "SKIP: sha512 lasx not registered"
	fi
	return 0
}

blake3_tests() {
	_pool="lsx_f_$$"
	_mnt="$WORKDIR/mnt_f/blake3"
	_file="$_mnt/data.bin"
	_feat=$(zpool get -H -o value feature@blake3 "$_pool" 2>/dev/null)

	log
	log "=== blake3 tests ==="
	check_impl_presence vfs.zfs.blake3_impl generic || return 1
	check_impl_presence vfs.zfs.blake3_impl lsx || return 1
	if [ "$_feat" = "disabled" ] || [ -z "$_feat" ]; then
		if ! zpool set feature@blake3=enabled "$_pool"; then
			fail "cannot enable blake3 feature"
			return 1
		fi
	fi
	mkdir -p "$_mnt"
	if ! zfs create -o checksum=blake3 -o recordsize=128k \
	    -o mountpoint="$_mnt" "$_pool/blake3"; then
		fail "cannot create blake3 dataset"
		return 1
	fi

	impl_cross_tests "$_pool" vfs.zfs.blake3_impl lsx \
	    "$_file" "blake3-lsx" || return 1
	if has_impl vfs.zfs.blake3_impl lasx; then
		impl_cross_tests "$_pool" vfs.zfs.blake3_impl lasx \
		    "$_file" "blake3-lasx" || return 1
	else
		log "SKIP: blake3 lasx not registered"
	fi
	return 0
}

raidz_tests() {
	log
	log "=== raidz tests ==="
	# Isolate raidz correctness from fletcher4 being tested above.
	set_impl vfs.zfs.fletcher_4_impl scalar || return 1
	set_impl vfs.zfs.vdev.raidz_impl lsx || return 1

	# raidz1: 1 parity + 2 data (3 child vdevs)
	_r1_p0="$WORKDIR/r1_p0"
	_r1_d0="$WORKDIR/r1_d0"
	_r1_d1="$WORKDIR/r1_d1"
	for _f in "$_r1_p0" "$_r1_d0" "$_r1_d1"; do make_vdev_file "$_f"; done
	_pool="lsxr1_$$"
	create_raidz_pool "$_pool" 1 "$_r1_p0" "$_r1_d0" "$_r1_d1" ||
	    return 1
	_r1_file="$RZ_FILE"
	_r1_hash="$RZ_HASH"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_p" "$_r1_d0"
	wait_scrub "$_pool" && ok "$_pool: scrub after reconstruction"

	# raidz2: 2 parity + 3 data (5 child vdevs)
	_pool="lsxr2_$$"
	_r2_p0="$WORKDIR/r2_p0"
	_r2_q0="$WORKDIR/r2_q0"
	_r2_d0="$WORKDIR/r2_d0"
	_r2_d1="$WORKDIR/r2_d1"
	_r2_d2="$WORKDIR/r2_d2"
	for _f in "$_r2_p0" "$_r2_q0" "$_r2_d0" "$_r2_d1" "$_r2_d2"; do
		make_vdev_file "$_f"
	done
	create_raidz_pool "$_pool" 2 \
	    "$_r2_p0" "$_r2_q0" "$_r2_d0" "$_r2_d1" "$_r2_d2" || return 1
	_r2_file="$RZ_FILE"
	_r2_hash="$RZ_HASH"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_p" \
	    "$_r2_d0"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_q" \
	    "$_r2_p0" "$_r2_d0"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_pq" \
	    "$_r2_d0" "$_r2_d1"
	wait_scrub "$_pool" && ok "$_pool: scrub after reconstruction"

	# raidz3: 3 parity + 2 data (5 child vdevs) covers P/Q/R/PQ/PR/QR.
	_pool="lsxr3_$$"
	_r3_p0="$WORKDIR/r3_p0"
	_r3_q0="$WORKDIR/r3_q0"
	_r3_r0="$WORKDIR/r3_r0"
	_r3_d0="$WORKDIR/r3_d0"
	_r3_d1="$WORKDIR/r3_d1"
	for _f in "$_r3_p0" "$_r3_q0" "$_r3_r0" "$_r3_d0" "$_r3_d1"; do
		make_vdev_file "$_f"
	done
	create_raidz_pool "$_pool" 3 \
	    "$_r3_p0" "$_r3_q0" "$_r3_r0" "$_r3_d0" "$_r3_d1" || return 1
	_r3_file="$RZ_FILE"
	_r3_hash="$RZ_HASH"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_p" \
	    "$_r3_d0"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_q" \
	    "$_r3_p0" "$_r3_d0"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_r" \
	    "$_r3_p0" "$_r3_q0" "$_r3_d0"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_pq" \
	    "$_r3_d0" "$_r3_d1"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_pr" \
	    "$_r3_q0" "$_r3_d0" "$_r3_d1"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_qr" \
	    "$_r3_p0" "$_r3_d0" "$_r3_d1"
	wait_scrub "$_pool" && ok "$_pool: scrub after reconstruction"

	# raidz3: 3 parity + 3 data (6 child vdevs) for rec_pqr.  Block
	# offsets on a 6-column raidz only visit one parity class, so test
	# both complementary 3-vdev sets.
	_pool="lsxr3b_$$"
	_r3b_p0="$WORKDIR/r3b_p0"
	_r3b_q0="$WORKDIR/r3b_q0"
	_r3b_r0="$WORKDIR/r3b_r0"
	_r3b_d0="$WORKDIR/r3b_d0"
	_r3b_d1="$WORKDIR/r3b_d1"
	_r3b_d2="$WORKDIR/r3b_d2"
	for _f in "$_r3b_p0" "$_r3b_q0" "$_r3b_r0" "$_r3b_d0" \
	    "$_r3b_d1" "$_r3b_d2"; do
		make_vdev_file "$_f"
	done
	create_raidz_pool "$_pool" 3 \
	    "$_r3b_p0" "$_r3b_q0" "$_r3b_r0" "$_r3b_d0" \
	    "$_r3b_d1" "$_r3b_d2" || return 1
	_r3b_file="$RZ_FILE"
	_r3b_hash="$RZ_HASH"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_pqr/set0" \
	    "$_r3b_d0" "$_r3b_d1" "$_r3b_d2"
	offline_case "$_pool" "$RZ_FILE" "$RZ_HASH" "rec_pqr/set1" \
	    "$_r3b_p0" "$_r3b_q0" "$_r3b_r0"
	wait_scrub "$_pool" && ok "$_pool: scrub after reconstruction"

	if has_impl vfs.zfs.vdev.raidz_impl lasx; then
		set_impl vfs.zfs.vdev.raidz_impl lasx || return 1

		# raidz1
		_pool="lsxr1_$$"
		offline_case "$_pool" "$_r1_file" "$_r1_hash" "lasx/rec_p" \
		    "$_r1_d0"
		wait_scrub "$_pool" &&
		    ok "$_pool: scrub after lasx reconstruction"

		# raidz2
		_pool="lsxr2_$$"
		offline_case "$_pool" "$_r2_file" "$_r2_hash" "lasx/rec_p" \
		    "$_r2_d0"
		offline_case "$_pool" "$_r2_file" "$_r2_hash" "lasx/rec_q" \
		    "$_r2_p0" "$_r2_d0"
		offline_case "$_pool" "$_r2_file" "$_r2_hash" "lasx/rec_pq" \
		    "$_r2_d0" "$_r2_d1"
		wait_scrub "$_pool" &&
		    ok "$_pool: scrub after lasx reconstruction"

		# raidz3
		_pool="lsxr3_$$"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_p" \
		    "$_r3_d0"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_q" \
		    "$_r3_p0" "$_r3_d0"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_r" \
		    "$_r3_p0" "$_r3_q0" "$_r3_d0"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_pq" \
		    "$_r3_d0" "$_r3_d1"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_pr" \
		    "$_r3_q0" "$_r3_d0" "$_r3_d1"
		offline_case "$_pool" "$_r3_file" "$_r3_hash" "lasx/rec_qr" \
		    "$_r3_p0" "$_r3_d0" "$_r3_d1"
		wait_scrub "$_pool" &&
		    ok "$_pool: scrub after lasx reconstruction"

		# raidz3 with 3 data columns for rec_pqr
		_pool="lsxr3b_$$"
		offline_case "$_pool" "$_r3b_file" "$_r3b_hash" \
		    "lasx/rec_pqr/set0" "$_r3b_d0" "$_r3b_d1" "$_r3b_d2"
		offline_case "$_pool" "$_r3b_file" "$_r3b_hash" \
		    "lasx/rec_pqr/set1" "$_r3b_p0" "$_r3b_q0" "$_r3b_r0"
		wait_scrub "$_pool" &&
		    ok "$_pool: scrub after lasx reconstruction"
	else
		log "SKIP: raidz lasx not registered"
	fi

	# Cycle through all raidz implementations while reconstructing.
	_pool="lsxr3b_$$"
	set_impl vfs.zfs.vdev.raidz_impl cycle || return 1
	if ! zpool offline "$_pool" "$_r3b_d0" >/dev/null 2>&1; then
		fail "cycle: cannot offline $_r3b_d0"
	else
		_i=0
		while [ "$_i" -lt 8 ]; do
			verify_file "$RZ_FILE" "$RZ_HASH" ||
			    fail "cycle reconstruction iteration $_i"
			_i=$((_i + 1))
		done
		ok "raidz cycle-mode reconstruction"
		zpool online "$_pool" "$_r3b_d0" >/dev/null 2>&1 || true
		wait_healthy "$_pool" || return 1
	fi

	# Final combined smoke test with LSX fletcher4 + LSX raidz.
	set_impl vfs.zfs.fletcher_4_impl lsx || return 1
	set_impl vfs.zfs.vdev.raidz_impl lsx || return 1
	write_random "$RZ_FILE" "$DATA_SIZE_MB" ||
	    die "combined write failed"
	RZ_HASH=$(hash_file "$RZ_FILE")
	sync
	reimport_pool "$_pool" || return 1
	verify_file "$RZ_FILE" "$RZ_HASH" &&
	    ok "combined fletcher4+raidz LSX write/read"
	wait_scrub "$_pool" && ok "combined fletcher4+raidz LSX scrub"

	if has_impl vfs.zfs.fletcher_4_impl lasx && \
	    has_impl vfs.zfs.vdev.raidz_impl lasx; then
		set_impl vfs.zfs.fletcher_4_impl lasx || return 1
		set_impl vfs.zfs.vdev.raidz_impl lasx || return 1
		write_random "$RZ_FILE" "$DATA_SIZE_MB" ||
		    die "combined LASX write failed"
		RZ_HASH=$(hash_file "$RZ_FILE")
		sync
		reimport_pool "$_pool" || return 1
		verify_file "$RZ_FILE" "$RZ_HASH" &&
		    ok "combined fletcher4+raidz LASX write/read"
		wait_scrub "$_pool" &&
		    ok "combined fletcher4+raidz LASX scrub"
	else
		log "SKIP: combined fletcher4+raidz LASX unavailable"
	fi

	return 0
}

main() {
	need_cmd sysctl
	need_cmd zpool
	need_cmd zfs
	need_cmd dd
	need_cmd truncate
	if ! command -v sha256 >/dev/null 2>&1 && \
	    ! command -v sha256sum >/dev/null 2>&1; then
		die "sha256 or sha256sum not found"
	fi
	need_cmd kldstat

	[ "$(id -u)" -eq 0 ] || die "must be run as root"
	if ! kldstat -m zfs >/dev/null 2>&1; then
		kldload zfs || die "cannot load zfs module"
	fi

	ORIG_FLETCHER=$(get_selected_impl vfs.zfs.fletcher_4_impl)
	ORIG_RAIDZ=$(get_selected_impl vfs.zfs.vdev.raidz_impl)
	ORIG_SHA256=$(get_selected_impl vfs.zfs.sha256_impl)
	ORIG_SHA512=$(get_selected_impl vfs.zfs.sha512_impl)
	ORIG_BLAKE3=$(get_selected_impl vfs.zfs.blake3_impl)
	[ -n "$ORIG_FLETCHER" ] || ORIG_FLETCHER=fastest
	[ -n "$ORIG_RAIDZ" ] || ORIG_RAIDZ=fastest
	[ -n "$ORIG_SHA256" ] || ORIG_SHA256=fastest
	[ -n "$ORIG_SHA512" ] || ORIG_SHA512=fastest
	[ -n "$ORIG_BLAKE3" ] || ORIG_BLAKE3=fastest

	log "fletcher4 impl: $(sysctl -n vfs.zfs.fletcher_4_impl 2>/dev/null)"
	log "raidz impl:     $(sysctl -n vfs.zfs.vdev.raidz_impl 2>/dev/null)"
	log "sha256 impl:    $(sysctl -n vfs.zfs.sha256_impl 2>/dev/null)"
	log "sha512 impl:    $(sysctl -n vfs.zfs.sha512_impl 2>/dev/null)"
	log "blake3 impl:    $(sysctl -n vfs.zfs.blake3_impl 2>/dev/null)"
	sysctl kstat.zfs.misc.fletcher_4_bench 2>/dev/null || true
	sysctl kstat.zfs.misc.vdev_raidz_bench 2>/dev/null || true

	check_impl_presence vfs.zfs.fletcher_4_impl lsx ||
	    die "LSX fletcher4 unavailable"
	check_impl_presence vfs.zfs.vdev.raidz_impl lsx ||
	    die "LSX raidz unavailable"
	check_impl_presence vfs.zfs.sha256_impl lsx ||
	    die "LoongArch LSX SHA256 unavailable"
	check_impl_presence vfs.zfs.sha512_impl lsx ||
	    die "LoongArch LSX SHA512 unavailable"
	check_impl_presence vfs.zfs.blake3_impl lsx ||
	    die "LoongArch LSX BLAKE3 unavailable"

	if has_impl vfs.zfs.fletcher_4_impl lasx; then
		check_impl_presence vfs.zfs.fletcher_4_impl lasx
	else
		log "SKIP: vfs.zfs.fletcher_4_impl does not list lasx"
	fi
	if has_impl vfs.zfs.vdev.raidz_impl lasx; then
		check_impl_presence vfs.zfs.vdev.raidz_impl lasx
	else
		log "SKIP: vfs.zfs.vdev.raidz_impl does not list lasx"
	fi
	if has_impl vfs.zfs.sha256_impl lasx; then
		check_impl_presence vfs.zfs.sha256_impl lasx
	else
		log "SKIP: vfs.zfs.sha256_impl does not list lasx"
	fi
	if has_impl vfs.zfs.sha512_impl lasx; then
		check_impl_presence vfs.zfs.sha512_impl lasx
	else
		log "SKIP: vfs.zfs.sha512_impl does not list lasx"
	fi
	if has_impl vfs.zfs.blake3_impl lasx; then
		check_impl_presence vfs.zfs.blake3_impl lasx
	else
		log "SKIP: vfs.zfs.blake3_impl does not list lasx"
	fi

	WORKDIR=$(mktemp -d /var/tmp/zfs_lsx_test.XXXXXX) ||
	    die "cannot create work directory"
	log "workdir: $WORKDIR"

	fletcher_4_tests || true
	sha256_tests || true
	sha512_tests || true
	blake3_tests || true
	raidz_tests || true
	FINISHED=1

	log
	log "Note: fletcher4 byteswap branch is not reachable from normal"
	log "little-endian pool I/O. It needs a direct test program/kernel"
	log "module calling fletcher_4_native()/fletcher_4_byteswap()."

	if [ "$FAILURES" -gt 0 ]; then
		return 1
	fi
	return 0
}

main "$@"
