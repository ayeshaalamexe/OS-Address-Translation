#!/bin/bash
# Runs the demo and checks the important results against hand-calculated values.
cd "$(dirname "$0")/.." || exit 1
out=$(./translate --demo)
pass=0; fail=0
check() {   # $1 = description, $2 = text that must appear in the output
    if grep -qF -- "$2" <<< "$out"; then echo "PASS: $1"; pass=$((pass+1))
    else echo "FAIL: $1"; fail=$((fail+1)); fi
}
check "IA-32 0010:3025 -> 0x7025"                 "RESULT: physical address = 0x7025"
check "IA-32 last byte of page -> 0x7FFF"          "RESULT: physical address = 0x7FFF"
check "IA-32 TLB hit on second access"             "[TLB  ] HIT  (4 KB page, vpn=0x403)"
check "IA-32 4 MB page -> 0x412345"                "RESULT: physical address = 0x412345"
check "Segment limit violation"                    "SEGMENT FAULT: offset 0x100000 exceeds limit 0xFFFFF"
check "Selector outside GDT"                       "SEGMENT FAULT: index outside GDT"
check "Page table entry missing"                   "PAGE FAULT: page table entry 0 not present"
check "Page directory entry missing"               "PAGE FAULT: page directory entry 512 not present"
check "PAE frame above 4 GB -> 0x5ABCDE025"        "RESULT: physical address = 0x5ABCDE025"
check "PAE 2 MB page -> 0x1001234AB"               "RESULT: physical address = 0x1001234AB"
check "PAE PDPT entry missing"                     "PAGE FAULT: PDPT entry 1 not present"
check "x86-64 4 KB page -> 0x1A2B3CABC"            "RESULT: physical address = 0x1A2B3CABC"
check "x86-64 TLB hit"                             "vpn=0x7F1234567) - no table walk"
check "x86-64 kernel page -> 0x55025"              "RESULT: physical address = 0x55025"
check "x86-64 2 MB page -> 0x200ABCDE"             "RESULT: physical address = 0x200ABCDE"
check "x86-64 1 GB page -> 0x80123456"             "RESULT: physical address = 0x80123456"
check "x86-64 non-canonical address"               "FAULT: non-canonical address"
check "x86-64 PML4 entry missing"                  "PAGE FAULT: PML4 entry 255 not present"
echo "Passed: $pass  Failed: $fail"
[ "$fail" -eq 0 ]
