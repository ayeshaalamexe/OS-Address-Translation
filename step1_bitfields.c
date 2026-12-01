/*
 * Topic 10 - Intel IA-32 / x86-64 Address Translation
 * STEP 1: Splitting addresses into their fields.
 *
 * Idea: every translation stage just slices an address into bit groups.
 * Each group is an INDEX into a table, except the last group (the OFFSET),
 * which is copied unchanged into the physical address.
 *
 * Build:  gcc -Wall -o step1 step1_bitfields.c
 * Run:    ./step1
 */
#include <stdio.h>
#include <stdint.h>

/* Extract 'count' bits of 'value' starting at bit 'low' (bit 0 = rightmost).
 * Shift right to drop the lower bits, then mask to keep only 'count' bits. */
static uint64_t bits(uint64_t value, int low, int count) {
    return (value >> low) & ((1ULL << count) - 1ULL);
}

/* ---- Segment selector (16 bits): index(13) | TI(1) | RPL(2) ---- */
static void split_selector(uint16_t sel) {
    printf("Selector 0x%04X -> index=%u  table=%s  RPL=%u\n",
           sel, (unsigned)bits(sel, 3, 13),
           bits(sel, 2, 1) ? "LDT" : "GDT",
           (unsigned)bits(sel, 0, 2));
}

/* ---- IA-32 two-level paging, 4 KB pages: 10 | 10 | 12 ---- */
static void split_ia32(uint32_t lin) {
    printf("IA-32 2-level  0x%08X -> dir=%u  table=%u  offset=0x%03X\n",
           lin, (unsigned)bits(lin, 22, 10),
           (unsigned)bits(lin, 12, 10), (unsigned)bits(lin, 0, 12));
}

/* ---- IA-32 4 MB page (PSE): 10 | 22 ---- */
static void split_ia32_4mb(uint32_t lin) {
    printf("IA-32 4MB page 0x%08X -> dir=%u  offset=0x%06X\n",
           lin, (unsigned)bits(lin, 22, 10), (unsigned)bits(lin, 0, 22));
}

/* ---- PAE: 2 | 9 | 9 | 12 ---- */
static void split_pae(uint32_t lin) {
    printf("PAE            0x%08X -> pdpt=%u  dir=%u  table=%u  offset=0x%03X\n",
           lin, (unsigned)bits(lin, 30, 2), (unsigned)bits(lin, 21, 9),
           (unsigned)bits(lin, 12, 9), (unsigned)bits(lin, 0, 12));
}

/* ---- x86-64: canonical check, then 9 | 9 | 9 | 9 | 12 ----
 * Only 48 bits are used. Bits 63..48 must all equal bit 47. */
static int is_canonical(uint64_t va) {
    uint64_t top = bits(va, 47, 17);          /* bits 63..47 */
    return top == 0 || top == 0x1FFFF;        /* all 0s or all 1s */
}

static void split_x86_64(uint64_t va) {
    printf("x86-64         0x%016llX -> ", (unsigned long long)va);
    if (!is_canonical(va)) { printf("NON-CANONICAL (fault)\n"); return; }
    printf("pml4=%u  pdpt=%u  dir=%u  table=%u  offset=0x%03X\n",
           (unsigned)bits(va, 39, 9), (unsigned)bits(va, 30, 9),
           (unsigned)bits(va, 21, 9), (unsigned)bits(va, 12, 9),
           (unsigned)bits(va, 0, 12));
}

int main(void) {
    split_selector(0x0010);            /* index 2, GDT, RPL 0 */
    split_selector(0x001F);            /* index 3, LDT, RPL 3 */
    printf("\n");
    split_ia32(0x00403025);            /* dir=1 table=3 offset=0x025 */
    split_ia32_4mb(0x00403025);
    split_pae(0xC0403025);
    printf("\n");
    split_x86_64(0x00007F1234567ABCULL);   /* canonical (user space) */
    split_x86_64(0xFFFF800000001000ULL);   /* canonical (kernel space) */
    split_x86_64(0x0000800000000000ULL);   /* NOT canonical */
    return 0;
}
