/*
 * Topic 10 - Intel IA-32 / x86-64 Address Translation
 * STEP 2: Segmentation + IA-32 two-level paging (4 KB pages)
 *
 * Logical (selector:offset) -> Linear -> Physical
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define PAGE_SIZE 4096
#define GDT_SIZE  4

/* ---------- Segment descriptor (one GDT entry) ---------- */
typedef struct {
    int      present;
    uint32_t base;
    uint32_t limit;      /* highest valid offset */
} SegDescriptor;

/* ---------- Page table entry / page directory entry ---------- */
typedef struct {
    int      present;
    uint32_t frame;      /* physical frame number */
} PTE;

typedef struct {
    int  present;
    PTE *table;          /* points to a page table of 1024 entries */
} PDE;

static SegDescriptor gdt[GDT_SIZE];
static PDE page_dir[1024];

static uint32_t bits(uint32_t v, int low, int count) {
    return (v >> low) & ((1u << count) - 1u);
}

/* ---------- Setup helper: map one page ---------- */
static void map_page(uint32_t linear, uint32_t frame) {
    uint32_t d = bits(linear, 22, 10);
    uint32_t t = bits(linear, 12, 10);
    if (!page_dir[d].present) {
        page_dir[d].table = calloc(1024, sizeof(PTE));
        page_dir[d].present = 1;
    }
    page_dir[d].table[t].present = 1;
    page_dir[d].table[t].frame = frame;
}

/* ---------- Stage 1: segmentation ---------- */
static int translate_segment(uint16_t selector, uint32_t offset, uint32_t *linear) {
    uint32_t index = selector >> 3;
    printf("  [Segment] selector=0x%04X -> index=%u, table=%s\n",
           selector, index, (selector & 4) ? "LDT" : "GDT");

    if (selector & 4) { printf("  SEGMENT FAULT: LDT not simulated\n"); return 0; }
    if (index >= GDT_SIZE) { printf("  SEGMENT FAULT: index outside GDT\n"); return 0; }
    if (!gdt[index].present) { printf("  SEGMENT FAULT: segment not present\n"); return 0; }

    printf("  [Segment] base=0x%08X limit=0x%08X offset=0x%08X\n",
           gdt[index].base, gdt[index].limit, offset);
    if (offset > gdt[index].limit) {
        printf("  SEGMENT FAULT: offset exceeds limit\n");
        return 0;
    }
    *linear = gdt[index].base + offset;
    printf("  [Segment] linear = base + offset = 0x%08X\n", *linear);
    return 1;
}

/* ---------- Stage 2: two-level paging ---------- */
static int walk_ia32(uint32_t linear, uint32_t *phys) {
    uint32_t d = bits(linear, 22, 10);
    uint32_t t = bits(linear, 12, 10);
    uint32_t off = bits(linear, 0, 12);
    printf("  [Paging ] dir=%u table=%u offset=0x%03X\n", d, t, off);

    if (!page_dir[d].present) {
        printf("  PAGE FAULT: page directory entry %u not present\n", d);
        return 0;
    }
    PTE *e = &page_dir[d].table[t];
    if (!e->present) {
        printf("  PAGE FAULT: page table entry %u not present\n", t);
        return 0;
    }
    *phys = e->frame * PAGE_SIZE + off;
    printf("  [Paging ] frame=%u -> physical = %u*4096 + 0x%03X = 0x%08X\n",
           e->frame, e->frame, off, *phys);
    return 1;
}

/* ---------- Full pipeline ---------- */
static void translate(uint16_t selector, uint32_t offset) {
    uint32_t linear, phys;
    printf("\nTranslate logical address 0x%04X:0x%08X\n", selector, offset);
    if (!translate_segment(selector, offset, &linear)) return;
    if (!walk_ia32(linear, &phys)) return;
    printf("  RESULT: physical address = 0x%08X\n", phys);
}

int main(void) {
    /* GDT: entry 0 stays empty (null descriptor), as on a real CPU */
    gdt[2] = (SegDescriptor){1, 0x00400000, 0x000FFFFF};  /* 1 MB segment */
    gdt[3] = (SegDescriptor){1, 0x80000000, 0x0000FFFF};  /* 64 KB segment */

    /* Page tables: linear 0x00403000 -> frame 7 */
    map_page(0x00403000, 7);

    translate(0x0010, 0x00003025);  /* works: expect 0x00007025        */
    translate(0x0010, 0x00003FFF);  /* last byte of the page           */
    translate(0x0010, 0x00100000);  /* offset > limit: segment fault   */
    translate(0x0010, 0x00000000);  /* page table entry not present    */
    translate(0x0018, 0x00000000);  /* page directory entry not present*/
    translate(0x0028, 0x00000000);  /* index 5: outside GDT            */
    translate(0x0008, 0x00000000);  /* index 1: segment not present    */
    return 0;
}
