/*
 * Topic 10 - Intel IA-32 / x86-64 Address Translation
 * STEP 5: x86-64 four-level paging
 *
 *  | sign ext (16) | pml4 (9) | pdpt (9) | dir (9) | table (9) | offset (12) |
 *  2 MB page: stops at the directory level (offset = 21 bits)
 *  1 GB page: stops at the PDPT level      (offset = 30 bits)
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define PAGE_SIZE 4096ULL
#define U(x) ((unsigned long long)(x))

typedef struct Node Node;
typedef struct { int present; int large; uint64_t frame; Node *next; } Entry;
struct Node { Entry e[512]; };

static Node *pml4;
static const char *level_name[4] = { "PML4", "PDPT", "page directory", "page table" };

static uint64_t bits(uint64_t v, int low, int count) {
    return (v >> low) & ((1ULL << count) - 1ULL);
}

static int is_canonical(uint64_t va) {          /* bits 63..47 all equal */
    uint64_t top = bits(va, 47, 17);
    return top == 0 || top == 0x1FFFF;
}

/* shift = 12 (4 KB page), 21 (2 MB page) or 30 (1 GB page) */
static void map_page64(uint64_t va, uint64_t frame, int shift) {
    int idx[4] = { (int)bits(va, 39, 9), (int)bits(va, 30, 9),
                   (int)bits(va, 21, 9), (int)bits(va, 12, 9) };
    int leaf = (shift == 30) ? 1 : (shift == 21) ? 2 : 3;
    if (!pml4) pml4 = calloc(1, sizeof(Node));
    Node *n = pml4;
    for (int i = 0; i < leaf; i++) {
        if (!n->e[idx[i]].present) {
            n->e[idx[i]].present = 1;
            n->e[idx[i]].next = calloc(1, sizeof(Node));
        }
        n = n->e[idx[i]].next;
    }
    Entry *e = &n->e[idx[leaf]];
    e->present = 1;
    e->large = (leaf != 3);
    e->frame = frame;
}

static int walk_x86_64(uint64_t va, uint64_t *phys) {
    int shift[4] = { 39, 30, 21, 12 };
    Node *n = pml4;
    for (int i = 0; i < 4; i++) {
        uint64_t idx = bits(va, shift[i], 9);
        printf("  [Walk] level %d (%s): index=%llu\n", i + 1, level_name[i], U(idx));
        if (!n || !n->e[idx].present) {
            printf("  PAGE FAULT: %s entry %llu not present\n", level_name[i], U(idx));
            return 0;
        }
        Entry *e = &n->e[idx];
        if (e->large || i == 3) {
            uint64_t off = va & ((1ULL << shift[i]) - 1ULL);
            *phys = e->frame * PAGE_SIZE + off;
            printf("  [Walk] %s page: frame=0x%llX offset=0x%llX\n",
                   i == 1 ? "1 GB" : i == 2 ? "2 MB" : "4 KB", U(e->frame), U(off));
            return 1;
        }
        n = e->next;
    }
    return 0;
}

static void translate(uint64_t va) {
    uint64_t phys;
    printf("\nTranslate virtual address 0x%016llX\n", U(va));
    if (!is_canonical(va)) {
        printf("  FAULT: non-canonical address (bits 63-48 must equal bit 47)\n");
        return;
    }
    if (walk_x86_64(va, &phys))
        printf("  RESULT: physical address = 0x%llX\n", U(phys));
}

int main(void) {
    map_page64(0x00007F1234567000ULL, 0x1A2B3C, 12);   /* 4 KB page            */
    map_page64(0xFFFF800000001000ULL, 0x55,     12);   /* kernel-space page    */
    map_page64(0x00007F0000200000ULL, 0x20000,  21);   /* 2 MB page            */
    map_page64(0x0000000040000000ULL, 0x80000,  30);   /* 1 GB page            */

    translate(0x00007F1234567ABCULL);  /* expect 0x1A2B3CABC  */
    translate(0xFFFF800000001025ULL);  /* expect 0x55025      */
    translate(0x00007F00002ABCDEULL);  /* 2 MB: expect 0x200ABCDE */
    translate(0x0000000040123456ULL);  /* 1 GB: expect 0x80123456 */
    translate(0x0000800000000000ULL);  /* non-canonical       */
    translate(0x00007F1234568000ULL);  /* page table entry missing */
    translate(0x00007F9999999000ULL);  /* PML4 entry missing  */
    return 0;
}
