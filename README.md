# LA10 — Virtual Memory Simulation with Approximate LRU

A C program that simulates multi-process virtual memory management under memory pressure. Multiple processes perform binary searches over large logical arrays; each memory access maps to a virtual page and triggers either a cache hit, a page fault with a free-frame allocation, or an **Approximate LRU** page replacement when physical memory is scarce.

---

## Overview

- **128 processes** (configurable via `search.txt`) run **round-robin** binary searches.
- Each process has a **page table** (up to 2,048 pages) and accesses pages as its search probes the array.
- **12,288 physical frames** are shared across all processes.
- When free frames drop to **NFFMIN (1,000)**, new faults trigger **page replacement** instead of using a fresh frame.
- Replacement uses a **16-bit history register** per page (approximate LRU) plus a **4-tier frame selection policy** from the Free Frame List (FFLIST).

The program prints per-process statistics: accesses, page faults, replacements, and which replacement attempt succeeded.

---

## Project Files

| File | Description |
|------|-------------|
| `LRU.c` | Main simulator source code |
| `search.txt` | Input workload (process count, search keys, array sizes) |
| `output.txt` | Sample summary output from a normal run |
| `verbose.txt` | Sample detailed trace output (compiled with `VERBOSE`) |
| `runsearch.exe` | Pre-built Windows executable (if present) |

---

## Requirements

- A C compiler (GCC, Clang, or MSVC)
- Standard C library (`stdio`, `stdlib`, `string`, `time`)
- Input file `search.txt` in the working directory (auto-generated if missing)

---

## Building

### Standard build (summary output only)

**GCC / MinGW:**
```bash
gcc -o LRU LRU.c
```

**MSVC:**
```bash
cl LRU.c
```

### Verbose build (per-access trace)

Define `VERBOSE` at compile time to log every hit, fault, replacement, history update, and process exit:

```bash
gcc -DVERBOSE -o LRU_verbose LRU.c
```

Redirect verbose output to a file (traces are very large):

```bash
./LRU_verbose > verbose.txt
```

On Windows:
```powershell
.\LRU_verbose.exe > verbose.txt
```

---

## Running

Place `search.txt` in the same directory as the executable, then run:

```bash
./LRU
```

Or on Windows:

```powershell
.\runsearch.exe
# or
.\LRU.exe
```

Save summary output:

```bash
./LRU > output.txt
```

If `search.txt` is missing, the program **auto-generates** a sample file with:
- **128 processes**
- **64 binary searches** per process
- Array sizes between **100,000 and 199,999** (within a factor of 2 of the spec)
- Random search keys in `[0, 2 × size)`

---

## Simulation Model

### Memory layout constants

| Constant | Value | Meaning |
|----------|-------|---------|
| `MAX_PROCESSES` | 500 | Maximum supported processes |
| `PAGES_PER_PROCESS` | 2048 | Virtual pages per process |
| `TOTAL_FRAMES` | 12,288 | Total physical frames |
| `NFFMIN` | 1,000 | Minimum free frames before replacement |

### Page Table Entry (16-bit `pt_entry`)

| Bits | Field |
|------|-------|
| 0–13 | Physical frame number (14 bits) |
| 14 | Reference bit (set on access) |
| 15 | Valid bit (page is in memory) |

Each page also has a **16-bit `history` register** used for approximate LRU.

## Architecture Diagram

┌─────────────────────────────────────────────────────────────┐
│                     search.txt (workload)                    │
└────────────────────────────┬────────────────────────────────┘
                             ▼
┌─────────────────────────────────────────────────────────────┐
│  Round-robin binary search (128 processes × 64 iterations)   │
│  mid → page = 10 + mid/1024 → handle_memory_access()         │
└────────────────────────────┬────────────────────────────────┘
                             ▼
        ┌────────────────────┴────────────────────┐
        ▼                    ▼                    ▼
   Page Table            FFLIST (12,288)     History registers
   (per process)         free frames +        (approximate LRU)
                         owner metadata
        │                    │
        └────────┬───────────┘
                 ▼
     Hit / Free frame / LRU replacement
                 ▼
         Per-PID statistics → stdout


## Design Notes

- **NFFMIN threshold**: Replacement only begins when free frames reach exactly 1,000, modeling a system that keeps a reserve pool.
- **Essential pages**: Pages 0–9 model code/stack/metadata that must stay resident.
- **FFLIST metadata**: Attempts 1 and 3 reuse frames previously owned by the same process, improving locality when processes re-fault similar pages.
- **Windows RNG**: `big_rand()` combines two `rand()` calls for larger random values when generating `search.txt`.

## Example Results (sample run)

From `output.txt` with the bundled `search.txt`:

| Metric | Value |
|--------|-------|
| Total accesses | 136,978 |
| Total faults | 15,336 (11.20%) |
| Total replacements | 5,328 (3.89%) |
| Attempt 1 / 2 / 3 / 4 | 15.35% / 18.77% / 65.88% / 0.00% |