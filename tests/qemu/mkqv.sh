#!/bin/bash
# QEMU TAF hash check test; TAF = any small tonie file (60 to 300 KB, fits the assets FAT;
# made up: make_test_taf.py x.taf 200)
NAME=verify
. "$(dirname "$0")/common.sh"
: "${TAF:?set TAF to a small .taf file}"
[ "$(stat -c %s "$TAF")" -gt 60000 ] || { echo "$TAF: too small, the test damages byte 54096"; exit 1; }
qemu_prepare "$T/qemu_verify_test.c"
python3 "$T/gen_taf_test_data.py" "$TAF" > "$WORK/main/taf_test_data.h"
qemu_build
