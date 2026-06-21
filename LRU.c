#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_PROCESSES 500
#define PAGES_PER_PROCESS 2048
#define TOTAL_FRAMES 12288
#define NFFMIN 1000

// Bitmasks for the 16-bit Page Table Entry
#define FRAME_MASK 0x3FFF  // Bits 0-13 store the 14-bit frame number
#define REF_BIT    0x4000  // Bit 14 stores the reference bit
#define VALID_BIT  0x8000  // Bit 15 stores the valid bit

typedef struct {
    unsigned short pt_entry; 
    unsigned short history;  
} PTE;

typedef struct {
    int frame;
    int last_owner;
    int last_page;
} FFLIST_Entry;

// Global Data Structures
PTE page_table[MAX_PROCESSES][PAGES_PER_PROCESS];
FFLIST_Entry fflist[TOTAL_FRAMES];
int nff = TOTAL_FRAMES; 

// Arrays to track specific processes
int array_sizes[MAX_PROCESSES];
int *search_keys[MAX_PROCESSES];

// Global Tracking Metrics
int proc_accesses[MAX_PROCESSES];
int proc_faults[MAX_PROCESSES];
int proc_replacements[MAX_PROCESSES];
int proc_attempts[MAX_PROCESSES][4];

// Utility function to generate massive random numbers for Windows compatibility
int big_rand() {
    return ((rand() & 0x7FFF) << 15) | (rand() & 0x7FFF);
}

// Generates the sample setup file
void generate_sample_search_txt() {
    FILE *fp = fopen("search.txt", "w");
    if (!fp) return;
    int n = 128; // Number of processes
    int m = 64;  // Searches per process
    fprintf(fp, "%d %d\n", n, m);
    for (int i = 0; i < n; i++) {
        // Size varies within a factor of 2 as per instructions
        int size = 100000 + (big_rand() % 100000);
        fprintf(fp, "%d %d", i, size);
        for (int j = 0; j < m; j++) {
            fprintf(fp, " %d", big_rand() % (2 * size));
        }
        fprintf(fp, "\n");
    }
    fclose(fp);
}

// Handle Page Table & Frame Allocations/Replacements
void handle_memory_access(int pid, int page) {
    proc_accesses[pid]++;
    unsigned short entry = page_table[pid][page].pt_entry;
    int is_valid = (entry & VALID_BIT) != 0;

    if (is_valid) {
        // Cache Hit: Turn on Reference Bit
        page_table[pid][page].pt_entry |= REF_BIT;
#ifdef VERBOSE
        printf("PID %3d | page %4d | HIT  (frame %d)\n", pid, page, entry & FRAME_MASK);
#endif
    } else {
        // Page Fault Triggered
        proc_faults[pid]++;

        if (nff > NFFMIN) {
            // Memory Available: Grab a free frame straightaway
            nff--;
            int f = fflist[nff].frame;

            page_table[pid][page].pt_entry = VALID_BIT | REF_BIT | (f & FRAME_MASK);
            page_table[pid][page].history = 0xFFFF; // New pages are marked MRU
#ifdef VERBOSE
            printf("PID %3d | page %4d | FAULT -> free frame %d granted (NFF=%d)\n", pid, page, f, nff);
#endif
        } else {
            // NFF == NFFMIN Triggered: Execute Approximate LRU
            proc_replacements[pid]++;

            int victim_page = -1;
            unsigned short min_hist = 0xFFFF;

            // Locate the valid page with the lowest history (excluding essential pages 0-9)
            // Using strictly less than (<) for standard stable tie-breaking
            for (int p = 10; p < PAGES_PER_PROCESS; p++) {
                if (page_table[pid][p].pt_entry & VALID_BIT) {
                    if (page_table[pid][p].history < min_hist) {
                        min_hist = page_table[pid][p].history;
                        victim_page = p;
                    }
                }
            }

            if (victim_page == -1) victim_page = 10; 
            int g = page_table[pid][victim_page].pt_entry & FRAME_MASK;

            int chosen_idx = -1;
            int attempt_type = -1;

            // Attempt 1: Frame whose last owner was 'pid' AND matching requested 'page'
            for (int i = 0; i < nff; i++) {
                if (fflist[i].last_owner == pid && fflist[i].last_page == page) {
                    chosen_idx = i;
                    attempt_type = 1;
                    break;
                }
            }

            // Attempt 2: Frame with no owner
            if (chosen_idx == -1) {
                for (int i = 0; i < nff; i++) {
                    if (fflist[i].last_owner == -1) {
                        chosen_idx = i;
                        attempt_type = 2;
                        break;
                    }
                }
            }

            // Attempt 3: Any frame previously owned by 'pid'
            if (chosen_idx == -1) {
                for (int i = 0; i < nff; i++) {
                    if (fflist[i].last_owner == pid) {
                        chosen_idx = i;
                        attempt_type = 3;
                        break;
                    }
                }
            }

            // Attempt 4: Completely random free frame
            if (chosen_idx == -1) {
                chosen_idx = rand() % nff;
                attempt_type = 4;
            }

            proc_attempts[pid][attempt_type - 1]++;
            int f = fflist[chosen_idx].frame;

#ifdef VERBOSE
            printf("PID %3d | page %4d | FAULT -> REPLACEMENT (NFF=%d) | victim page %d (frame %d, hist=0x%04X) evicted | "
                   "Attempt %d succeeded -> frame %d allocated\n",
                   pid, page, nff, victim_page, g, min_hist, attempt_type, f);
#endif

            // Remove selected replacement frame 'f' from FFLIST
            fflist[chosen_idx] = fflist[nff - 1];
            nff--;

            // Terminate Victim Page Mapping
            page_table[pid][victim_page].pt_entry = 0;
            page_table[pid][victim_page].history = 0;

            // Load new page Mapping
            page_table[pid][page].pt_entry = VALID_BIT | REF_BIT | (f & FRAME_MASK);
            page_table[pid][page].history = 0xFFFF;

            // Add the victim frame 'g' back into the FFLIST pool
            fflist[nff].frame = g;
            fflist[nff].last_owner = pid;
            fflist[nff].last_page = victim_page;
            nff++;
        }
    }
}

// Updates local history for all valid pages a process holds
void update_process_history(int pid) {
#ifdef VERBOSE
    printf("PID %3d | end-of-iteration history update:", pid);
    int printed = 0;
#endif
    for (int p = 10; p < PAGES_PER_PROCESS; p++) {
        if (page_table[pid][p].pt_entry & VALID_BIT) {
            unsigned short ref = (page_table[pid][p].pt_entry & REF_BIT) >> 14;
#ifdef VERBOSE
            unsigned short old_hist = page_table[pid][p].history;
#endif
            page_table[pid][p].history = (page_table[pid][p].history >> 1) | (ref << 15);
            page_table[pid][p].pt_entry &= ~REF_BIT;
#ifdef VERBOSE
            printf(" page %d(0x%04X->0x%04X,ref=%d)", p, old_hist, page_table[pid][p].history, ref);
            printed = 1;
#endif
        }
    }
#ifdef VERBOSE
    if (!printed) printf(" (no valid non-essential pages)");
    printf("\n");
#endif
}

// Discards frames when a process finishes
void clean_and_exit_process(int pid) {
#ifdef VERBOSE
    int released = 0;
#endif
    for (int p = 0; p < PAGES_PER_PROCESS; p++) {
        if (page_table[pid][p].pt_entry & VALID_BIT) {
            int g = page_table[pid][p].pt_entry & FRAME_MASK;
            
            fflist[nff].frame = g;
            fflist[nff].last_owner = -1;
            fflist[nff].last_page = -1;
            nff++;

            page_table[pid][p].pt_entry = 0;
            page_table[pid][p].history = 0;
#ifdef VERBOSE
            released++;
#endif
        }
    }
#ifdef VERBOSE
    printf("PID %3d | EXIT -> released %d frames back to FFLIST (NFF now %d)\n", pid, released, nff);
#endif
}

int main() {
    srand((unsigned)time(NULL));

    // Ensure search.txt exists
    FILE *fp = fopen("search.txt", "r");
    if (!fp) {
        generate_sample_search_txt();
        fp = fopen("search.txt", "r");
        if (!fp) {
            printf("Error creating/reading search.txt\n");
            return 1;
        }
    }

    int n, m;
    if (fscanf(fp, "%d %d", &n, &m) != 2) return 1;

    for (int i = 0; i < n; i++) {
        int pid, size;
        if (fscanf(fp, "%d %d", &pid, &size) != 2) return 1;
        array_sizes[i] = size;
        search_keys[i] = (int *)malloc(m * sizeof(int));
        for (int j = 0; j < m; j++) {
            fscanf(fp, "%d", &search_keys[i][j]);
        }
    }
    fclose(fp);

    // Initialize FFLIST
    nff = TOTAL_FRAMES;
    for (int i = 0; i < TOTAL_FRAMES; i++) {
        fflist[i].frame = i;
        fflist[i].last_owner = -1;
        fflist[i].last_page = -1;
    }

    // Allocate 10 essential frames
    for (int i = 0; i < n; i++) {
        for (int p = 0; p < 10; p++) {
            nff--;
            int f = fflist[nff].frame;
            page_table[i][p].pt_entry = VALID_BIT | (f & FRAME_MASK);
            page_table[i][p].history = 0xFFFF;
        }
    }

    // Round-robin binary searches
    for (int step = 0; step < m; step++) {
        for (int i = 0; i < n; i++) {
            int target = search_keys[i][step];
            int low = 0;
            int high = array_sizes[i] - 1;

            while (low <= high) {
                int mid = low + (high - low) / 2;
                
                // FIXED: Direct calculation assuming 1024 integers per 4KB page
                int page = 10 + (mid / 1024);
                if (page > 2047) page = 2047; // Safety bound

                handle_memory_access(i, page);

                int mid_val = 2 * mid; 
                if (mid_val == target) break;
                else if (mid_val < target) low = mid + 1;
                else high = mid - 1;
            }
            update_process_history(i);
        }
    }

    // Wrap up
    for (int i = 0; i < n; i++) {
        clean_and_exit_process(i);
        free(search_keys[i]);
    }

    // Output stats
    printf("\n+++ Page access summary +++\n");
    printf("%-5s %-10s %-16s %-16s %-30s\n", "PID", "Accesses", "Faults", "Replacements", "Attempts");
    
    int total_accesses = 0, total_faults = 0, total_replacements = 0;
    int total_attempts[4] = {0, 0, 0, 0};

    for (int i = 0; i < n; i++) {
        double f_pct = (proc_accesses[i] > 0) ? ((double)proc_faults[i] / proc_accesses[i]) * 100.0 : 0.0;
        double r_pct = (proc_accesses[i] > 0) ? ((double)proc_replacements[i] / proc_accesses[i]) * 100.0 : 0.0;
        double a_pct[4] = {0};
        for (int j = 0; j < 4; j++) {
            a_pct[j] = (proc_replacements[i] > 0) ? ((double)proc_attempts[i][j] / proc_replacements[i]) * 100.0 : 0.0;
        }

        printf("%-5d %-10d %-4d (%5.2f%%)   %-4d (%5.2f%%)   %-2d + %-2d + %-2d + %-2d (%.2f%% + %.2f%% + %.2f%% + %.2f%%)\n",
               i, proc_accesses[i], proc_faults[i], f_pct, proc_replacements[i], r_pct,
               proc_attempts[i][0], proc_attempts[i][1], proc_attempts[i][2], proc_attempts[i][3],
               a_pct[0], a_pct[1], a_pct[2], a_pct[3]);

        total_accesses += proc_accesses[i];
        total_faults += proc_faults[i];
        total_replacements += proc_replacements[i];
        for (int j = 0; j < 4; j++) total_attempts[j] += proc_attempts[i][j];
    }

    double tf_pct = (total_accesses > 0) ? ((double)total_faults / total_accesses) * 100.0 : 0.0;
    double tr_pct = (total_accesses > 0) ? ((double)total_replacements / total_accesses) * 100.0 : 0.0;
    double ta_pct[4] = {0};
    for (int j = 0; j < 4; j++) {
        ta_pct[j] = (total_replacements > 0) ? ((double)total_attempts[j] / total_replacements) * 100.0 : 0.0;
    }

    printf("----------------------------------------------------------------------------------------------------\n");
    printf("%-5s %-10d %-4d (%5.2f%%)   %-4d (%5.2f%%)   %-2d + %-2d + %-2d + %-2d (%.2f%% + %.2f%% + %.2f%% + %.2f%%)\n",
           "Total", total_accesses, total_faults, tf_pct, total_replacements, tr_pct,
           total_attempts[0], total_attempts[1], total_attempts[2], total_attempts[3],
           ta_pct[0], ta_pct[1], ta_pct[2], ta_pct[3]);

    return 0;
}