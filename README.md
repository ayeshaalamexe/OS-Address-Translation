# Topic 10 - Intel IA-32 and x86-64 Address Translation

**Student:** [your name], [registration number] (single-student project, all parts written by me)
**Course:** Operating Systems - Semester Project, Memory Management, Topic 10

A C simulator that translates an address through segmentation, IA-32 two-level
paging, PAE (three-level) paging and x86-64 four-level paging, using a TLB with
LRU replacement. Every step of every translation is printed, so each run is a
worked example.

## Requirements
Ubuntu (or any Linux) with `gcc` and `make`. No root access is needed.
```
sudo apt install build-essential      # only if gcc is missing
```

## Build
```
make            # builds ./translate and the step programs
```
or without make: `gcc -Wall -Wextra -pedantic -o translate address_translation.c`

## Run
```
./translate                 # interactive menu
./translate --demo          # all worked examples
./translate --experiment    # TLB size vs hit ratio, writes tlb_experiment.csv
make test                   # 18 automatic checks against hand-calculated values
bash demo.sh                # compile + tests + scripted menu session
```

## Files
| File | Purpose |
|---|---|
| `address_translation.c` | Final program (menu, all modes, TLB, experiment) |
| `step1_bitfields.c` | Splitting addresses into fields |
| `step2_ia32_translate.c` | Segmentation + two-level paging + faults |
| `step3_tlb.c` | Adds the TLB (LRU, hit/miss, EAT) |
| `step4_pae.c` | PAE: PDPT, 64-bit entries, 36-bit physical, 2 MB pages |
| `step5_x86_64.c` | x86-64: 4 levels, canonical check, 2 MB and 1 GB pages |
| `tests/run_tests.sh` | Automatic checks of the main results and faults |
| `tests/session_menu.txt` | Input for a scripted menu session |
| `sample_output/` | Saved output of every program and the TLB experiment CSV |

## Address formats simulated
| Mode | Split (high -> low) | Physical address |
|---|---|---|
| IA-32, 4 KB pages | 10 + 10 + 12 | 32 bit |
| IA-32, 4 MB page | 10 + 22 | 32 bit |
| PAE, 4 KB pages | 2 + 9 + 9 + 12 | 36 bit |
| PAE, 2 MB page | 2 + 9 + 21 | 36 bit |
| x86-64, 4 KB / 2 MB / 1 GB | 9 + 9 + 9 + 9 + 12 / ... + 21 / ... + 30 | up to 52 bit |

Segmentation (selector -> GDT descriptor -> base + limit check) is applied in
the IA-32 and PAE modes. In x86-64 mode segment bases are treated as 0 (flat).

## Test inputs used
Selectors in the simulated GDT: `0010` (base 0x400000, limit 0xFFFFF),
`0018` (base 0x80000000, limit 0xFFFF), `0020` (flat, base 0).

| Mode | Input | Expected result |
|---|---|---|
| IA-32 | `0010:00003025` | linear 0x00403025 -> physical 0x7025 |
| IA-32 | `0010:00003FFF` | TLB hit -> 0x7FFF |
| IA-32 | `0020:00812345` | 4 MB page -> 0x412345 |
| IA-32 | `0010:00100000` | segment fault (offset > limit) |
| PAE | `0020:C0403025` | physical 0x5ABCDE025 (above 4 GB) |
| PAE | `0020:801234AB` | 2 MB page -> 0x1001234AB |
| x86-64 | `00007F1234567ABC` | physical 0x1A2B3CABC |
| x86-64 | `00007F00002ABCDE` | 2 MB page -> 0x200ABCDE |
| x86-64 | `0000000040123456` | 1 GB page -> 0x80123456 |
| x86-64 | `0000800000000000` | non-canonical fault |

## Design notes
* One `Mode` structure describes each paging scheme (levels, bits per level,
  names, where large pages are allowed). A single generic `walk()` and a single
  generic TLB then work for all three modes.
* TLB entries store the page size, so 4 KB, 2 MB, 4 MB and 1 GB pages can all
  be cached. Replacement is LRU.
* Effective access time: hit = T_tlb + T_mem; miss = T_tlb + (levels + 1) x T_mem,
  with T_tlb = 10 ns and T_mem = 100 ns (assumed values).

## Limitations
* No demand paging: a page fault is reported, not serviced.
* No permission bits (read/write, user/supervisor, NX), accessed/dirty bits or
  PCID/ASID; the LDT is not simulated.
* Physical memory contents are not simulated, only the address mapping.
* The page tables are built by hand in `setup()` for the test cases.

## References
* A. Silberschatz et al., *Operating System Concepts* - section on Intel 32- and
  64-bit architectures (Main Memory chapter; add your edition and section number).
* Intel 64 and IA-32 Architectures Software Developer's Manual, Volume 3A
  (segmentation and paging chapters).
