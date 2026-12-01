/*
 * Topic 10 - Intel IA-32 / x86-64 Address Translation
 * STEP 4: PAE (Physical Address Extension) paging
 *
 * 32-bit linear address -> 3 levels: PDPT (4 entries) -> Page Directory (512)
 * -> Page Table (512). Entries are 64 bits wide, physical addresses 36 bits.
 *
 *   | pdpt (2) | dir (9) | table (9) | offset (12) |
 *   or, for a 2 MB page:  | pdpt (2) | dir (9) | offset (21) |
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define PAGE_SIZE   4096ULL
#define MAX_FRAME   (1ULL << 24)      /* 36-bit physical / 4 KB = 24-bit frame */

typedef struct { int present; uint64_t frame; } PAE_PTE;

typedef struct {
    int      present;
    int      large;        /* 1 = this entry maps a 2 MB page directly */
    uint64_t frame;        /* for a large page: first 4 KB frame number */
    PAE_PTE *table;        /* page table (512 entries) if not large */
} PAE_PDE;

typedef struct { int present; PAE_PDE *dir; } PDPTE;

static PDPTE pdpt[4];

static uint64_t bits(uint64_t v, int low, int count) {
    return (v >> low) & ((1ULL << count) - 1ULL);
}

static PAE_PDE *get_dir(uint32_t linear) {
    uint64_t p = bits(linear, 30, 2);
    if (!pdpt[p].present) {
        pdpt[p].dir = calloc(512, sizeof(PAE_PDE));
        pdpt[p].present = 1;
    }
    return pdpt[p].dir;
}

/* Map one 4 KB page */
static void map_page_pae(uint32_t linear, uint64_t frame) {
    if (frame >= MAX_FRAME) { printf("map error: frame too large for 36 bits\n"); return; }
    PAE_PDE *dir = get_dir(linear);
    uint64_t d = bits(linear, 21, 9), t = bits(linear, 12, 9);
    if (!dir[d].present) {
        dir[d].table = calloc(512, sizeof(PAE_PTE));
        dir[d].present = 1;
    }
    dir[d].table[t].present = 1;
    dir[d].table[t].frame = frame;
}

/* Map one 2 MB page (frame must be a multiple of 512) */
static void map_large_pae(uint32_t linear, uint64_t frame) {
    PAE_PDE *dir = get_dir(linear);
    uint64_t d = bits(linear, 21, 9);
    dir[d].present = 1;
    dir[d].large = 1;
    dir[d].frame = frame;
}

static int walk_pae(uint32_t linear, uint64_t *phys) {
    uint64_t p = bits(linear, 30, 2), d = bits(linear, 21, 9);
    uint64_t t = bits(linear, 12, 9), off = bits(linear, 0, 12);
    printf("  [PAE] pdpt=%llu dir=%llu\n", (unsigned long long)p, (unsigned long long)d);

    if (!pdpt[p].present) {
        printf("  PAGE FAULT: PDPT entry %llu not present\n", (unsigned long long)p);
        return 0;
    }
    PAE_PDE *pde = &pdpt[p].dir[d];
    if (!pde->present) {
        printf("  PAGE FAULT: page directory entry %llu not present\n", (unsigned long long)d);
        return 0;
    }
    if (pde->large) {                       /* 2 MB page: skip the page table */
        uint64_t off21 = bits(linear, 0, 21);
        *phys = pde->frame * PAGE_SIZE + off21;
        printf("  [PAE] 2 MB page: physical = 0x%llX*4096 + 0x%06llX = 0x%09llX\n",
               (unsigned long long)pde->frame, (unsigned long long)off21,
               (unsigned long long)*phys);
        return 1;
    }
    printf("  [PAE] table=%llu offset=0x%03llX\n",
           (unsigned long long)t, (unsigned long long)off);
    PAE_PTE *pte = &pde->table[t];
    if (!pte->present) {
        printf("  PAGE FAULT: page table entry %llu not present\n", (unsigned long long)t);
        return 0;
    }
    *phys = pte->frame * PAGE_SIZE + off;
    printf("  [PAE] frame=0x%llX -> physical = 0x%llX*4096 + 0x%03llX = 0x%09llX\n",
           (unsigned long long)pte->frame, (unsigned long long)pte->frame,
           (unsigned long long)off, (unsigned long long)*phys);
    return 1;
}

static void translate(uint32_t linear) {
    uint64_t phys;
    printf("\nTranslate linear 0x%08X (PAE)\n", linear);
    if (walk_pae(linear, &phys))
        printf("  RESULT: physical address = 0x%09llX (36-bit)\n", (unsigned long long)phys);
}

int main(void) {
    map_page_pae(0xC0403000, 0x5ABCDE);   /* frame above 4 GB: needs PAE      */
    map_page_pae(0x00403000, 7);          /* same low address as Step 2       */
    map_large_pae(0x80000000, 0x100000);  /* 2 MB page starting at 4 GB       */

    translate(0xC0403025);   /* expect 0x5ABCDE025                            */
    translate(0x00403025);   /* expect 0x000007025                            */
    translate(0x801234AB);   /* 2 MB page: expect 0x1001234AB                 */
    translate(0x40000000);   /* PDPT entry 1 not present                      */
    translate(0xC0800000);   /* page directory entry not present              */
    translate(0xC0404000);   /* page table entry not present                  */
    return 0;
}
