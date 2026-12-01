/*
 * Topic 10 - Intel IA-32 / x86-64 Address Translation
 * STEP 3: Segmentation + two-level paging + TLB (LRU replacement)
 *
 * Logical (selector:offset) -> Linear -> [TLB] -> Physical
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define PAGE_SIZE 4096
#define GDT_SIZE  4
#define TLB_SIZE  4

/* ---------- Segment descriptor ---------- */
typedef struct { int present; uint32_t base; uint32_t limit; } SegDescriptor;

/* ---------- Page table structures ---------- */
typedef struct { int present; uint32_t frame; } PTE;
typedef struct { int present; PTE *table; } PDE;

/* ---------- TLB entry ---------- */
typedef struct {
    int      valid;
    uint32_t vpn;        /* virtual page number = linear >> 12 */
    uint32_t frame;
    unsigned long last_used;   /* for LRU */
} TLBEntry;

static SegDescriptor gdt[GDT_SIZE];
static PDE page_dir[1024];
static TLBEntry tlb[TLB_SIZE];
static unsigned long clock_tick = 0;
static int hits = 0, misses = 0;

static uint32_t bits(uint32_t v, int low, int count) {
    return (v >> low) & ((1u << count) - 1u);
}

static void map_page(uint32_t linear, uint32_t frame) {
    uint32_t d = bits(linear, 22, 10), t = bits(linear, 12, 10);
    if (!page_dir[d].present) {
        page_dir[d].table = calloc(1024, sizeof(PTE));
        page_dir[d].present = 1;
    }
    page_dir[d].table[t].present = 1;
    page_dir[d].table[t].frame = frame;
}

/* ---------- TLB functions ---------- */
static int tlb_lookup(uint32_t vpn, uint32_t *frame) {
    for (int i = 0; i < TLB_SIZE; i++) {
        if (tlb[i].valid && tlb[i].vpn == vpn) {
            tlb[i].last_used = ++clock_tick;     /* refresh LRU */
            *frame = tlb[i].frame;
            return 1;
        }
    }
    return 0;
}

static void tlb_insert(uint32_t vpn, uint32_t frame) {
    int victim = 0;
    for (int i = 0; i < TLB_SIZE; i++) {         /* use a free slot first */
        if (!tlb[i].valid) { victim = i; goto place; }
    }
    for (int i = 1; i < TLB_SIZE; i++)           /* else evict least recently used */
        if (tlb[i].last_used < tlb[victim].last_used) victim = i;
    printf("  [TLB    ] full -> evicting LRU entry: vpn=0x%05X (slot %d)\n",
           tlb[victim].vpn, victim);
place:
    tlb[victim].valid = 1;
    tlb[victim].vpn = vpn;
    tlb[victim].frame = frame;
    tlb[victim].last_used = ++clock_tick;
}

static void tlb_flush(void) {
    for (int i = 0; i < TLB_SIZE; i++) tlb[i].valid = 0;
    printf("\n*** TLB flushed (as on a CR3 reload) ***\n");
}

static void tlb_print(void) {
    printf("  TLB contents: ");
    for (int i = 0; i < TLB_SIZE; i++) {
        if (tlb[i].valid) printf("[vpn=0x%05X->f%u] ", tlb[i].vpn, tlb[i].frame);
        else printf("[empty] ");
    }
    printf("\n");
}

/* ---------- Stage 1: segmentation ---------- */
static int translate_segment(uint16_t selector, uint32_t offset, uint32_t *linear) {
    uint32_t index = selector >> 3;
    printf("  [Segment] selector=0x%04X -> index=%u\n", selector, index);
    if (selector & 4)            { printf("  SEGMENT FAULT: LDT not simulated\n"); return 0; }
    if (index >= GDT_SIZE)       { printf("  SEGMENT FAULT: index outside GDT\n"); return 0; }
    if (!gdt[index].present)     { printf("  SEGMENT FAULT: segment not present\n"); return 0; }
    if (offset > gdt[index].limit) {
        printf("  SEGMENT FAULT: offset 0x%08X exceeds limit 0x%08X\n",
               offset, gdt[index].limit);
        return 0;
    }
    *linear = gdt[index].base + offset;
    printf("  [Segment] linear = 0x%08X + 0x%08X = 0x%08X\n",
           gdt[index].base, offset, *linear);
    return 1;
}

/* ---------- Stage 2: paging with TLB ---------- */
static int translate_page(uint32_t linear, uint32_t *phys) {
    uint32_t vpn = linear >> 12, off = bits(linear, 0, 12);
    uint32_t d = bits(linear, 22, 10), t = bits(linear, 12, 10);
    uint32_t frame;

    if (tlb_lookup(vpn, &frame)) {
        hits++;
        printf("  [TLB    ] HIT  vpn=0x%05X -> frame %u (no table walk)\n", vpn, frame);
    } else {
        misses++;
        printf("  [TLB    ] MISS vpn=0x%05X -> walking page tables\n", vpn);
        printf("  [Paging ] dir=%u table=%u offset=0x%03X\n", d, t, off);
        if (!page_dir[d].present) {
            printf("  PAGE FAULT: page directory entry %u not present\n", d);
            return 0;
        }
        if (!page_dir[d].table[t].present) {
            printf("  PAGE FAULT: page table entry %u not present\n", t);
            return 0;
        }
        frame = page_dir[d].table[t].frame;
        tlb_insert(vpn, frame);
    }
    *phys = frame * PAGE_SIZE + off;
    printf("  [Paging ] physical = %u*4096 + 0x%03X = 0x%08X\n", frame, off, *phys);
    return 1;
}

static void translate(uint16_t selector, uint32_t offset) {
    uint32_t linear, phys;
    printf("\nTranslate 0x%04X:0x%08X\n", selector, offset);
    if (!translate_segment(selector, offset, &linear)) return;
    if (!translate_page(linear, &phys)) return;
    printf("  RESULT: physical address = 0x%08X\n", phys);
    tlb_print();
}

static void print_stats(void) {
    int total = hits + misses;
    double ratio = total ? (double)hits / total : 0.0;
    double t_tlb = 10.0, t_mem = 100.0;           /* assumed times in ns */
    /* hit : TLB + 1 memory access
       miss: TLB + 2 table reads (dir, table) + 1 memory access */
    double eat = ratio * (t_tlb + t_mem) + (1.0 - ratio) * (t_tlb + 3.0 * t_mem);
    printf("\n=== TLB statistics ===\n");
    printf("Hits=%d  Misses=%d  Hit ratio=%.1f%%\n", hits, misses, ratio * 100.0);
    printf("Effective access time = %.1f ns (TLB=%.0fns, memory=%.0fns)\n",
           eat, t_tlb, t_mem);
}

int main(void) {
    gdt[2] = (SegDescriptor){1, 0x00400000, 0x000FFFFF};
    gdt[3] = (SegDescriptor){1, 0x80000000, 0x0000FFFF};

    /* six pages -> more than the 4 TLB slots, so eviction will happen */
    map_page(0x00403000, 7);
    map_page(0x00404000, 9);
    map_page(0x00405000, 11);
    map_page(0x00406000, 13);
    map_page(0x00407000, 15);

    translate(0x0010, 0x00003025);  /* MISS  (page 0x403)                 */
    translate(0x0010, 0x00003FFF);  /* HIT   (same page)                  */
    translate(0x0010, 0x00004010);  /* MISS  (page 0x404)                 */
    translate(0x0010, 0x00005020);  /* MISS  (page 0x405)                 */
    translate(0x0010, 0x00006030);  /* MISS  (page 0x406) -> TLB full     */
    translate(0x0010, 0x00007040);  /* MISS  -> evicts LRU (page 0x403)   */
    translate(0x0010, 0x00003025);  /* MISS again: 0x403 was evicted      */
    translate(0x0010, 0x00007048);  /* HIT                                */
    translate(0x0010, 0x00100000);  /* SEGMENT FAULT                      */
    translate(0x0010, 0x00008000);  /* PAGE FAULT                         */

    print_stats();
    tlb_flush();
    translate(0x0010, 0x00007040);  /* MISS after flush                   */
    return 0;
}
