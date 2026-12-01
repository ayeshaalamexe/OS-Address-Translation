/*
 * Topic 10 - Intel IA-32 and x86-64 Address Translation Simulator
 * STEP 6 (final program): segmentation, two-level paging, PAE,
 * x86-64 four-level paging and a TLB, with a menu.
 *
 * Build:  gcc -Wall -Wextra -o translate address_translation.c
 * Run:    ./translate            (menu)
 *         ./translate --demo     (all worked examples)
 *         ./translate --experiment   (TLB size vs hit ratio, writes a CSV)
 *
 * Idea: all three paging modes are described by a small table
 * (levels, bits per level). One generic walk() and one generic TLB
 * then work for every mode.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PAGE_SIZE  4096ULL
#define MAX_TLB    64
#define MAX_LEVELS 4
#define GDT_SIZE   5
#define T_TLB      10.0     /* assumed TLB access time (ns)    */
#define T_MEM      100.0    /* assumed memory access time (ns) */
#define U(x) ((unsigned long long)(x))

static int verbose = 1;
#define LOG(...) do { if (verbose) printf(__VA_ARGS__); } while (0)

/* ------------------------------------------------------------------ */
/* Data structures                                                     */
/* ------------------------------------------------------------------ */
typedef struct Table Table;
typedef struct { int present; int large; uint64_t frame; Table *next; } Entry;
struct Table { int n; Entry e[]; };

typedef struct {
    int valid, shift;            /* shift: 12 = 4 KB, 21 = 2 MB, 22 = 4 MB, 30 = 1 GB */
    uint64_t vpn, pbase;         /* virtual page number, physical page base           */
    unsigned long last;          /* for LRU                                           */
} TLBEntry;

typedef struct {
    const char *name;
    int levels;
    int bits[MAX_LEVELS];
    const char *lname[MAX_LEVELS];
    int large_ok[MAX_LEVELS];    /* may this level hold a large page? */
    int addr_bits, phys_bits;
    Table *root;
    TLBEntry tlb[MAX_TLB];
    int tlb_size;
    unsigned long tick;
    long hits, misses, faults;
} Mode;

typedef struct { int present; uint32_t base, limit; } Seg;

static Mode modes[3];            /* 0 = IA-32, 1 = PAE, 2 = x86-64 */
static Seg  gdt[GDT_SIZE];

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */
static const char *size_name(int shift) {
    return shift == 12 ? "4 KB" : shift == 21 ? "2 MB" : shift == 22 ? "4 MB" : "1 GB";
}

static int shift_of(const Mode *m, int level) {      /* bit position of this level's index */
    int s = 12;
    for (int j = level + 1; j < m->levels; j++) s += m->bits[j];
    return s;
}

static uint64_t index_of(const Mode *m, uint64_t va, int level) {
    return (va >> shift_of(m, level)) & ((1ULL << m->bits[level]) - 1ULL);
}

static Table *new_table(int n) {
    Table *t = calloc(1, sizeof(Table) + (size_t)n * sizeof(Entry));
    t->n = n;
    return t;
}

/* ------------------------------------------------------------------ */
/* Building the page tables                                            */
/* ------------------------------------------------------------------ */
/* leaf = level that holds the final entry (last level = 4 KB page) */
static int map(Mode *m, uint64_t va, uint64_t frame, int leaf) {
    if (frame >= (1ULL << (m->phys_bits - 12))) {
        printf("map error: frame 0x%llX does not fit in %d-bit physical address\n",
               U(frame), m->phys_bits);
        return 0;
    }
    if (leaf != m->levels - 1 && !m->large_ok[leaf]) {
        printf("map error: level %d cannot hold a large page\n", leaf + 1);
        return 0;
    }
    if (frame & ((1ULL << (shift_of(m, leaf) - 12)) - 1)) {
        printf("map error: frame 0x%llX is not aligned for this page size\n", U(frame));
        return 0;
    }
    if (!m->root) m->root = new_table(1 << m->bits[0]);
    Table *t = m->root;
    for (int i = 0; i < leaf; i++) {
        Entry *e = &t->e[index_of(m, va, i)];
        if (!e->present) {
            e->present = 1;
            e->next = new_table(1 << m->bits[i + 1]);
        }
        t = e->next;
    }
    Entry *e = &t->e[index_of(m, va, leaf)];
    e->present = 1;
    e->large = (leaf != m->levels - 1);
    e->frame = frame;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Page-table walk                                                     */
/* ------------------------------------------------------------------ */
static int walk(Mode *m, uint64_t va, uint64_t *phys, int *page_shift) {
    Table *t = m->root;
    for (int i = 0; i < m->levels; i++) {
        int s = shift_of(m, i);
        uint64_t idx = index_of(m, va, i);
        LOG("  [Walk ] level %d (%s): index=%llu\n", i + 1, m->lname[i], U(idx));
        if (!t || !t->e[idx].present) {
            printf("  PAGE FAULT: %s entry %llu not present\n", m->lname[i], U(idx));
            return 0;
        }
        Entry *e = &t->e[idx];
        if (e->large || i == m->levels - 1) {
            uint64_t off = va & ((1ULL << s) - 1ULL);
            *phys = e->frame * PAGE_SIZE + off;
            *page_shift = s;
            LOG("  [Walk ] %s page: frame=0x%llX offset=0x%llX\n",
                size_name(s), U(e->frame), U(off));
            return 1;
        }
        t = e->next;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* TLB                                                                 */
/* ------------------------------------------------------------------ */
static int tlb_lookup(Mode *m, uint64_t va, uint64_t *phys) {
    for (int i = 0; i < m->tlb_size; i++) {
        TLBEntry *t = &m->tlb[i];
        if (t->valid && (va >> t->shift) == t->vpn) {
            t->last = ++m->tick;
            *phys = t->pbase + (va & ((1ULL << t->shift) - 1ULL));
            LOG("  [TLB  ] HIT  (%s page, vpn=0x%llX) - no table walk\n",
                size_name(t->shift), U(t->vpn));
            return 1;
        }
    }
    return 0;
}

static void tlb_insert(Mode *m, uint64_t va, uint64_t phys, int shift) {
    int v = -1;
    for (int i = 0; i < m->tlb_size; i++)
        if (!m->tlb[i].valid) { v = i; break; }
    if (v < 0) {                                   /* full: evict LRU */
        v = 0;
        for (int i = 1; i < m->tlb_size; i++)
            if (m->tlb[i].last < m->tlb[v].last) v = i;
        LOG("  [TLB  ] full -> evicting LRU entry (slot %d, vpn=0x%llX)\n",
            v, U(m->tlb[v].vpn));
    }
    m->tlb[v].valid = 1;
    m->tlb[v].shift = shift;
    m->tlb[v].vpn = va >> shift;
    m->tlb[v].pbase = phys - (va & ((1ULL << shift) - 1ULL));
    m->tlb[v].last = ++m->tick;
}

static void tlb_flush(Mode *m) {
    for (int i = 0; i < MAX_TLB; i++) m->tlb[i].valid = 0;
}

/* TLB first, page-table walk only on a miss */
static int paging(Mode *m, uint64_t va, uint64_t *phys) {
    if (tlb_lookup(m, va, phys)) { m->hits++; return 1; }
    m->misses++;
    LOG("  [TLB  ] MISS - walking the page tables\n");
    int shift;
    if (!walk(m, va, phys, &shift)) { m->faults++; return 0; }
    tlb_insert(m, va, *phys, shift);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Segmentation (IA-32 and PAE modes)                                  */
/* ------------------------------------------------------------------ */
static int segment(uint16_t sel, uint32_t off, uint32_t *linear) {
    uint32_t index = sel >> 3;
    LOG("  [Seg  ] selector=0x%04X -> index=%u, table=%s, RPL=%u\n",
        sel, index, (sel & 4) ? "LDT" : "GDT", sel & 3);
    if (sel & 4)             { printf("  SEGMENT FAULT: LDT not simulated\n"); return 0; }
    if (index >= GDT_SIZE)   { printf("  SEGMENT FAULT: index outside GDT\n"); return 0; }
    if (!gdt[index].present) { printf("  SEGMENT FAULT: segment not present\n"); return 0; }
    if (off > gdt[index].limit) {
        printf("  SEGMENT FAULT: offset 0x%X exceeds limit 0x%X\n", off, gdt[index].limit);
        return 0;
    }
    *linear = gdt[index].base + off;
    LOG("  [Seg  ] linear = base 0x%X + offset 0x%X = 0x%08X\n",
        gdt[index].base, off, *linear);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Full translations                                                   */
/* ------------------------------------------------------------------ */
static void translate32(Mode *m, uint16_t sel, uint32_t off) {
    uint32_t linear;
    uint64_t phys;
    printf("\n[%s] logical address %04X:%08X\n", m->name, sel, off);
    if (!segment(sel, off, &linear)) return;
    if (paging(m, linear, &phys))
        printf("  RESULT: physical address = 0x%llX\n", U(phys));
}

static void translate64(Mode *m, uint64_t va) {
    uint64_t phys;
    printf("\n[%s] virtual address 0x%016llX\n", m->name, U(va));
    uint64_t top = va >> 47;                       /* bits 63..47 */
    if (top != 0 && top != 0x1FFFF) {
        printf("  FAULT: non-canonical address (bits 63-48 must equal bit 47)\n");
        m->faults++;
        return;
    }
    LOG("  [Seg  ] 64-bit mode: segment bases are 0 (flat), so linear = virtual\n");
    if (paging(m, va, &phys))
        printf("  RESULT: physical address = 0x%llX\n", U(phys));
}

/* ------------------------------------------------------------------ */
/* Setup                                                               */
/* ------------------------------------------------------------------ */
static void init_modes(void) {
    modes[0] = (Mode){ .name = "IA-32", .levels = 2, .bits = {10, 10},
        .lname = {"page directory", "page table"}, .large_ok = {1, 0},
        .addr_bits = 32, .phys_bits = 32, .tlb_size = 4 };
    modes[1] = (Mode){ .name = "PAE", .levels = 3, .bits = {2, 9, 9},
        .lname = {"PDPT", "page directory", "page table"}, .large_ok = {0, 1, 0},
        .addr_bits = 32, .phys_bits = 36, .tlb_size = 4 };
    modes[2] = (Mode){ .name = "x86-64", .levels = 4, .bits = {9, 9, 9, 9},
        .lname = {"PML4", "PDPT", "page directory", "page table"}, .large_ok = {0, 1, 1, 0},
        .addr_bits = 48, .phys_bits = 52, .tlb_size = 4 };
}

static void setup(void) {
    gdt[2] = (Seg){1, 0x00400000, 0x000FFFFF};   /* selector 0x0010: 1 MB segment  */
    gdt[3] = (Seg){1, 0x80000000, 0x0000FFFF};   /* selector 0x0018: 64 KB segment */
    gdt[4] = (Seg){1, 0x00000000, 0xFFFFFFFF};   /* selector 0x0020: flat segment  */

    Mode *a = &modes[0], *p = &modes[1], *x = &modes[2];

    /* IA-32: five 4 KB pages, one 4 MB page, and 64 pages for the experiment */
    map(a, 0x00403000, 7, 1);   map(a, 0x00404000, 9, 1);   map(a, 0x00405000, 11, 1);
    map(a, 0x00406000, 13, 1);  map(a, 0x00407000, 15, 1);
    map(a, 0x00800000, 0x400, 0);                     /* 4 MB page -> physical 4 MB */
    for (int i = 0; i < 64; i++) map(a, 0x01000000ULL + i * PAGE_SIZE, 100 + i, 1);

    /* PAE: a frame above 4 GB, a low page, and a 2 MB page */
    map(p, 0xC0403000, 0x5ABCDE, 2);
    map(p, 0x00403000, 7, 2);
    map(p, 0x80000000, 0x100000, 1);

    /* x86-64: user page, kernel page, 2 MB page, 1 GB page */
    map(x, 0x00007F1234567000ULL, 0x1A2B3C, 3);
    map(x, 0xFFFF800000001000ULL, 0x55, 3);
    map(x, 0x00007F0000200000ULL, 0x20000, 2);
    map(x, 0x0000000040000000ULL, 0x80000, 1);
}

/* ------------------------------------------------------------------ */
/* Statistics, demo, experiment                                        */
/* ------------------------------------------------------------------ */
static double eat(const Mode *m, double h) {
    return h * (T_TLB + T_MEM) + (1.0 - h) * (T_TLB + (m->levels + 1) * T_MEM);
}

static void show_state(void) {
    for (int k = 0; k < 3; k++) {
        Mode *m = &modes[k];
        long total = m->hits + m->misses;
        double h = total ? (double)m->hits / total : 0.0;
        printf("\n=== %s: TLB size %d ===\n", m->name, m->tlb_size);
        for (int i = 0; i < m->tlb_size; i++) {
            if (m->tlb[i].valid)
                printf("  slot %2d: vpn=0x%llX (%s page) -> phys base 0x%llX\n",
                       i, U(m->tlb[i].vpn), size_name(m->tlb[i].shift), U(m->tlb[i].pbase));
        }
        printf("  hits=%ld misses=%ld faults=%ld hit ratio=%.1f%%", m->hits, m->misses,
               m->faults, h * 100.0);
        if (total) printf("  EAT=%.1f ns", eat(m, h));
        printf("\n");
    }
}

static void demo(void) {
    Mode *a = &modes[0], *p = &modes[1], *x = &modes[2];
    printf("##### IA-32: segmentation + two-level paging + TLB #####");
    translate32(a, 0x0010, 0x00003025);   /* MISS, 0x7025                */
    translate32(a, 0x0010, 0x00003FFF);   /* HIT (same page), 0x7FFF     */
    translate32(a, 0x0020, 0x00812345);   /* 4 MB page, 0x412345         */
    translate32(a, 0x0010, 0x00100000);   /* offset beyond limit         */
    translate32(a, 0x0010, 0x00000000);   /* page table entry missing    */
    translate32(a, 0x0018, 0x00000000);   /* page directory entry missing*/
    translate32(a, 0x0028, 0x00000000);   /* selector outside the GDT    */

    printf("\n\n##### PAE: three levels, 36-bit physical addresses #####");
    translate32(p, 0x0020, 0xC0403025);   /* frame above 4 GB            */
    translate32(p, 0x0020, 0xC0403FFF);   /* HIT                         */
    translate32(p, 0x0020, 0x00403025);   /* low page                    */
    translate32(p, 0x0020, 0x801234AB);   /* 2 MB page                   */
    translate32(p, 0x0020, 0x40000000);   /* PDPT entry missing          */
    translate32(p, 0x0020, 0xC0404000);   /* page table entry missing    */

    printf("\n\n##### x86-64: four levels, canonical addresses #####");
    translate64(x, 0x00007F1234567ABCULL);  /* MISS                      */
    translate64(x, 0x00007F1234567DEFULL);  /* HIT (same page)           */
    translate64(x, 0xFFFF800000001025ULL);  /* kernel-space page         */
    translate64(x, 0x00007F00002ABCDEULL);  /* 2 MB page                 */
    translate64(x, 0x0000000040123456ULL);  /* 1 GB page                 */
    translate64(x, 0x0000800000000000ULL);  /* non-canonical             */
    translate64(x, 0x00007F1234568000ULL);  /* page table entry missing  */
    translate64(x, 0x00007F9999999000ULL);  /* PML4 entry missing        */

    show_state();
}

static void experiment(void) {
    Mode *m = &modes[0];
    int sizes[] = {1, 2, 4, 8, 16, 32, 64};
    int old = m->tlb_size;
    FILE *f = fopen("tlb_experiment.csv", "w");
    if (f) fprintf(f, "tlb_size,hit_ratio_percent,eat_ia32_ns,eat_pae_ns,eat_x86_64_ns\n");

    printf("\nTLB experiment: 2000 accesses, 80%% to 8 hot pages, 20%% spread over 64 pages\n");
    printf("(times: TLB=%.0f ns, memory=%.0f ns)\n\n", T_TLB, T_MEM);
    printf("%8s %10s %12s %12s %12s\n", "TLB size", "hit ratio", "EAT IA-32", "EAT PAE", "EAT x86-64");

    for (int k = 0; k < 7; k++) {
        m->tlb_size = sizes[k];
        tlb_flush(m);
        m->hits = m->misses = m->faults = 0;
        verbose = 0;
        uint32_t x = 12345;
        for (int n = 0; n < 2000; n++) {
            x = x * 1103515245u + 12345u;
            int hot = ((x >> 8) % 100) < 80;
            x = x * 1103515245u + 12345u;
            uint64_t page = hot ? (x >> 16) % 8 : (x >> 16) % 64;
            uint64_t va = 0x01000000ULL + page * PAGE_SIZE + (x & 0xFFF);
            uint64_t phys;
            paging(m, va, &phys);
        }
        verbose = 1;
        double h = (double)m->hits / (m->hits + m->misses);
        printf("%8d %9.1f%% %9.1f ns %9.1f ns %9.1f ns\n", sizes[k], h * 100.0,
               eat(&modes[0], h), eat(&modes[1], h), eat(&modes[2], h));
        if (f) fprintf(f, "%d,%.1f,%.1f,%.1f,%.1f\n", sizes[k], h * 100.0,
                       eat(&modes[0], h), eat(&modes[1], h), eat(&modes[2], h));
    }
    if (f) { fclose(f); printf("\nResults written to tlb_experiment.csv (use it for the graph).\n"); }
    m->tlb_size = old;
    tlb_flush(m);
    m->hits = m->misses = m->faults = 0;
}

/* ------------------------------------------------------------------ */
/* Menu                                                                */
/* ------------------------------------------------------------------ */
static void menu_translate32(Mode *m) {
    char line[128];
    unsigned long long sel, off;
    printf("Selectors: 0010 (base 400000, limit FFFFF), 0018 (base 80000000, limit FFFF),\n"
           "           0020 (flat: base 0, limit FFFFFFFF)\n");
    printf("Enter selector and offset in hex (e.g. 0010 3025): ");
    if (!fgets(line, sizeof line, stdin)) return;
    if (sscanf(line, "%llx %llx", &sel, &off) != 2) { printf("Invalid input.\n"); return; }
    translate32(m, (uint16_t)sel, (uint32_t)off);
}

static void menu_translate64(Mode *m) {
    char line[128];
    unsigned long long va;
    printf("Enter a 64-bit virtual address in hex (e.g. 00007F1234567ABC): ");
    if (!fgets(line, sizeof line, stdin)) return;
    if (sscanf(line, "%llx", &va) != 1) { printf("Invalid input.\n"); return; }
    translate64(m, va);
}

static void menu(void) {
    char line[64];
    for (;;) {
        printf("\n===== IA-32 / x86-64 Address Translation Simulator =====\n"
               "1) IA-32   : segmentation + 2-level paging + TLB\n"
               "2) PAE     : segmentation + 3-level paging + TLB\n"
               "3) x86-64  : 4-level paging + TLB\n"
               "4) Run all worked examples (demo)\n"
               "5) TLB experiment (size vs hit ratio)\n"
               "6) Show TLB contents and statistics\n"
               "7) Flush all TLBs\n"
               "8) Set TLB size (1-%d)\n"
               "0) Exit\n"
               "Choice: ", MAX_TLB);
        if (!fgets(line, sizeof line, stdin)) return;
        int c = atoi(line);
        if (c == 1) menu_translate32(&modes[0]);
        else if (c == 2) menu_translate32(&modes[1]);
        else if (c == 3) menu_translate64(&modes[2]);
        else if (c == 4) demo();
        else if (c == 5) experiment();
        else if (c == 6) show_state();
        else if (c == 7) { for (int k = 0; k < 3; k++) tlb_flush(&modes[k]); printf("TLBs flushed.\n"); }
        else if (c == 8) {
            printf("New TLB size: ");
            if (!fgets(line, sizeof line, stdin)) return;
            int s = atoi(line);
            if (s < 1 || s > MAX_TLB) { printf("Size must be 1-%d.\n", MAX_TLB); continue; }
            for (int k = 0; k < 3; k++) { modes[k].tlb_size = s; tlb_flush(&modes[k]); }
            printf("TLB size set to %d (TLBs flushed).\n", s);
        }
        else if (c == 0 && line[0] == '0') return;
        else printf("Invalid choice.\n");
    }
}

int main(int argc, char **argv) {
    init_modes();
    setup();
    if (argc > 1 && strcmp(argv[1], "--demo") == 0) { demo(); return 0; }
    if (argc > 1 && strcmp(argv[1], "--experiment") == 0) { experiment(); return 0; }
    menu();
    return 0;
}
