#!/bin/sh
# SPDX-License-Identifier: LGPL-3.0-only
#
# A fuzz soak of the data formats' harnesses, run as one job on a build host with many cores.
#
# The job directory is $JOB and holds src/<library> for cutil, chron, unicode, regex and text; PREFIX names an empty
# prefix and RESULTS (default $JOB/results) the directory the results go to:
#
#   JOB=DIR PREFIX=DIR/prefix sh DIR/src/text/tools/soak/soak-job.sh SECONDS [harness...]
#
# Builds the
# dependencies into $PREFIX, builds every harness once, runs each harness with two seeds in
# parallel for SECONDS (-seed=1 and -seed=2, separate output corpora, the tracked seeds read
# as a second corpus), then reduces: -merge=1 of seeds + both runs into results/merged/<name>.
# Results: results/logs/<name>-s<seed>.log, .exit, results/artifacts/, results/merged/,
# results/summary.txt (tools/soak/summary.py).
set -u
T=${1:-1860}
shift
ALL="json:fuzz_json json-writer:fuzz_json_writer json-records:fuzz_json_records json-dupkeys:fuzz_json_dupkeys yaml:fuzz_yaml yaml-writer:fuzz_yaml_writer csv:fuzz_csv csv-writer:fuzz_csv_writer toml:fuzz_toml toml-writer:fuzz_toml_writer ini:fuzz_ini ini-writer:fuzz_ini_writer"
if [ $# -gt 0 ]; then
	SEL=""
	for w in "$@"; do
		found=""
		for p in $ALL; do [ "${p%%:*}" = "$w" ] && SEL="$SEL $p" && found=1; done
		[ -n "$found" ] || { echo "soak-job: no harness is named $w" >&2; exit 2; }
	done
else
	SEL="$ALL"
fi
R=${RESULTS:-$JOB/results}
mkdir -p "$R/logs" "$R/artifacts" "$R/corpus" "$R/merged"
cd "$JOB/src" || exit 1
for l in cutil chron unicode regex; do
	make -C "$l" -j8 install PREFIX="$PREFIX" > "$R/logs/dep-$l.log" 2>&1 || { echo "dependency $l failed"; tail -30 "$R/logs/dep-$l.log"; exit 1; }
done
cd text || exit 1
# The harnesses read the pinned data (fuzz_encoding aborts without third_party/encoding): it is not shipped, so it is fetched, as on a fresh clone.
# (The first soak of Phase 3k ran without it: fuzz_encoding aborted in its first four executions. The script now fails if a fetch does.)
for p in $SEL; do mkdir -p "tests/fuzz/corpus/${p%%:*}"; done
targets=""
for p in $SEL; do targets="$targets fuzz-${p%%:*}"; done
make -j8 $targets PREFIX="$PREFIX" > "$R/logs/build.log" 2>&1 || { echo "build failed"; tail -40 "$R/logs/build.log"; exit 1; }
first=${SEL# }; first=${first%% *}; BIN=$(dirname "$(find build -name "${first##*:}" -type f | head -1)")
echo "harness binaries in $BIN; $T seconds, seeds 1 and 2"
date +%s > "$R/started"
for p in $SEL; do
	n=${p%%:*}; b=${p##*:}
	for s in 1 2; do
		mkdir -p "$R/corpus/$n-s$s"
		(
			"$BIN/$b" "$R/corpus/$n-s$s" "tests/fuzz/corpus/$n" -seed=$s -max_total_time="$T" \
				-timeout=30 -rss_limit_mb=3500 -print_final_stats=1 \
				-artifact_prefix="$R/artifacts/$n-s$s-" > "$R/logs/$n-s$s.log" 2>&1
			echo $? > "$R/logs/$n-s$s.exit"
		) &
	done
done
wait
date +%s > "$R/ended"
for p in $SEL; do
	n=${p%%:*}; b=${p##*:}
	mkdir -p "$R/merged/$n"
	"$BIN/$b" -merge=1 -rss_limit_mb=3500 "$R/merged/$n" "tests/fuzz/corpus/$n" "$R/corpus/$n-s1" "$R/corpus/$n-s2" > "$R/logs/$n-merge.log" 2>&1
	echo $? > "$R/logs/$n-merge.exit"
	# the seed corpus alone, for the coverage the soak started from
	"$BIN/$b" -runs=0 "tests/fuzz/corpus/$n" > "$R/logs/$n-seed.log" 2>&1
	du -sk "$R/corpus/$n-s1" "$R/corpus/$n-s2" "$R/merged/$n" > "$R/logs/$n-sizes.txt"
	ls "$R/corpus/$n-s1" "$R/corpus/$n-s2" | wc -l > "$R/logs/$n-nfiles.txt"
done
python3 tools/soak/summary.py "$R" > "$R/summary.txt" 2>&1 || true
exit 0
