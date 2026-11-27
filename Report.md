# Report

## Part 1

All Part 1 files are under floder `part1/`:

| Directory | Content |
|-|-|
| `config/` | Baseline and all variant ChampSim JSON configurations |
| `results/` | Original stdout (`*.txt`) and ChampSim JSON statistics (`*.json`) of every run |
| `csv/` | Final result tables: `capacity_results.csv`, `conflict_results.csv` |

### Reproducible configurations

- **ChampSim revision**: the course ChampSim from Project 1; repository commit `6a89a74`.
- **Configurations**: `part1/config/champsim_proj3_<name>_config.json`.
- **Configured latencies**: computed by the default model in `inc/cache_builder.h`:
  `total = max(2, round((sets·ways)^0.343 · 0.416 · (1 + 0.04·log2(ways))))`, `fill = ceil(total/2)`, `hit = total − fill`.
- **Build** (for each configuration):
    ```bash
    ./config.sh part1/config/champsim_proj3_<name>_config.json
    make -j $(nproc)
    ```
- **Run** (take the baseline for example):
    ```bash
    ./bin/champsim_proj3_baseline --json part1/raw/baseline_capacity.json \
        --warmup-instructions 20000000 --simulation-instructions 100000000 \
        traces/cache-capacity.champsimtrace.xz > part1/raw/baseline_capacity.txt
    ./bin/champsim_proj3_baseline --json part1/raw/baseline_conflict.json \
        --warmup-instructions 20000000 --simulation-instructions 100000000 \
        traces/cache-conflict.champsimtrace.xz > part1/raw/baseline_conflict.txt
    ```
    The variants use `./bin/champsim_proj3_part1_<id>` and write `part1/raw/part1_<id>_<trace>.{json,txt}`.
- **Evidence of success**: all 8 stdout files end with `ChampSim completed all CPUs`. Every ROI shows ≥ 100,000,000 measured instructions.

### Capacity allocation results (`cache-capacity`)

**Organizations**:

|Config|L1D sets × ways|L1D KiB|L1D hit/fill|L2C sets × ways|L2C KiB|L2C hit/fill|L1D+L2C KiB|MSHR (L1I/L1D/L2C)|
|-|-|-|-|-|-|-|-|-|
|A: baseline|64 × 12|48|2/3|2048 × 16|2048|8/9|2096|16/16/20|
|B: part1_3_1|256 × 11|176|3/4|2048 × 15|1920|8/9|2096|16/16/20|
|C: part1_3_2|256 × 27|432|5/5|2048 × 13|1664|8/8|2096|16/16/20|
|D: part1_3_3|256 × 7|112|3/3|1024 × 31|1984|8/9|2096|16/16/20|

**Results**:

|Config|IPC|Cycles|L1D ACCESS|L1D MISS|L1D MERGE|L1D miss rate|L1D MPKI|L2C ACCESS|L2C MISS|L2C MERGE|L2C miss rate|L2C MPKI|
|-|-|-|-|-|-|-|-|-|-|-|-|-|
|A|0.6983|143,207,464|22,222,170|22,222,170|0|100.00%|222.22|22,222,169|0|0|0.00%|0.00|
|B|**1.4325**|**69,806,747**|22,222,188|6,271,350|0|28.22%|62.71|6,271,350|0|0|0.00%|0.00|
|C|1.2799|78,130,636|22,222,238|5,555,558|0|**25.00%**|**55.56**|5,555,558|0|0|0.00%|0.00|
|D|0.8570|116,685,244|22,222,216|15,930,135|0|71.69%|159.30|15,930,135|0|0|0.00%|0.00|

**Coupled sets/ways changes.** Capacity is set by sets × ways, and the total budget is fixed. Moving capacity into L1D therefore means taking ways (or sets) away from L2C. B moves 128 KiB = 2048 sets × 1 way, so L2C goes from 16 to 15 ways. C moves 384 KiB, i.e. 3 L2C ways. L1D then gets 256 sets and the remaining ways (11 or 27) needed to hit 176/432 KiB exactly. D keeps the L2C close to full size by halving its sets to 1024 and raising ways to 31. This frees 64 KiB for a 112 KiB L1D (256 × 7). Each change also changes the latency model's inputs. More ways and more capacity both increase the computed latency: C's 432 KiB, 27-way L1D costs 5/5 cycles instead of 2/3.

**Which allocation is best?** B (176 KiB L1D / 1920 KiB L2C) has the highest IPC: 1.4325, 2.05× the baseline, with 51% fewer cycles than A. All runs measure the same 100M-instruction window and the same number of L1D loads (≈22.22M). The cycle difference therefore comes from how loads are serviced: B has the second-lowest miss count and a short L1D latency (3/4).

**Hot working set and reuse.** About 75% of loads go to a 96 KiB hot region, and 25% go to a 1 MiB warm region. Both regions are visited in a fixed pseudo-random cyclic order.
- **A (48 KiB)** cannot hold the 96 KiB hot set. The access order is cyclic and replacement is LRU, so every line is evicted before it is reused. The result is a 100% L1D miss rate: 0 hits in 22.2M loads, the classic LRU thrashing pattern. Every load then becomes an L2C access (22.2M).
- **C (432 KiB)** holds the whole hot set comfortably. Its 25.00% miss rate (exactly 5,555,558 misses ≈ ¼ of 22.2M loads) matches the warm-region share. The 1 MiB warm sweep exceeds L1D, so warm loads miss and hot loads hit.
- **B (176 KiB)** also holds the hot set (1536 lines ≈ 6 lines per set across 256 sets, with 11 ways). Warm-region fills sometimes push hot lines out of LRU sets, which adds about 0.72M misses (28.22% vs 25%).
- **D (112 KiB)** is only slightly larger than the hot set (7 ways vs ≈ 6 hot lines per set). Interleaved warm fills evict hot lines before reuse, so the miss rate is 71.69%.
- L2C LOAD ACCESS equals L1D LOAD MISS in every run, because L2C only sees L1D misses. Fewer L1D misses therefore mean fewer L2C accesses.

**Does a lower miss rate always give a higher IPC? No.** C has the lowest L1D miss rate (25.00%) and MPKI (55.56), yet it is 8.3M cycles slower than B. C's L1D removes 715,792 misses relative to B, and each miss costs only an 8/9-cycle L2C hit. Every one of the 22.2M L1D accesses, however, pays the longer 5-cycle hit latency, 2 cycles more than B's 3, and fills take 5 cycles instead of 4. The latency paid on all accesses outweighs the savings on the few avoided misses. AMAT shows the same trade-off, which the measured cycles confirm.

**Is L2C capacity insufficient? No.** Every allocation has 0 L2C LOAD misses (miss rate 0.00%, MPKI 0), including C with the smallest L2C (1664 KiB) and D with halved sets. The ≈ 1.1 MiB footprint fits in every tested L2C, and the 20M-instruction warmup removes compulsory misses before the ROI. The L2C miss rate of 0 is meaningful here because L2C still receives millions of accesses. Performance is bounded by the L1D, not by L2C capacity. Taking capacity from L2C costs nothing on this trace, as long as the L1D does not become too slow.

### Associativity results (`cache-conflict`)

**Organizations**:

|Config|L1D sets × ways|L1D KiB|L1D hit/fill|Set-index bits (PA)|
|-|-|-|-|-|
|part1_4_1|128 × 6|48|2/2|[12:6]|
|part1_4_2 (= baseline)|64 × 12|48|2/3|[11:6]|
|part1_4_3|32 × 24|48|2/3|[10:6]|

`part1_4_2` is the baseline organization. Its configuration and results are identical to `baseline_conflict` (same IPC and counters).

**Results**:

|Config|IPC|Cycles|L1D ACCESS|L1D MISS|L1D MERGE|L1D miss rate|L1D MPKI|L2C ACCESS|L2C MISS|L2C MERGE|L2C miss rate|L2C MPKI|
|-|-|-|-|-|-|-|-|-|-|-|-|-|
|128 × 6|0.6154|162,499,356|22,222,191|19,444,399|2|87.50%|194.44|19,444,395|0|0|0.00%|0.00|
|64 × 12|0.5294|188,888,148|22,222,202|22,222,138|2|100.00%|222.22|22,222,135|0|0|0.00%|0.00|
|32 × 24|**1.5000**|**66,666,535**|22,222,197|0|0|**0.00%**|**0.00**|0|0|0|N/A|0.00|

**Changing sets also changes address mapping; changing ways may change the default latency**. 
- Address mapping. Changing the number of sets changes the set-index bits of the physical address. Compared with the baseline (64 × 12), the 128 × 6 configuration additionally uses PA[12] as a set-index bit, potentially distributing cache lines that previously conflicted within the same set across different sets. Despite its lower associativity, its L1D miss rate decreases from nearly 100% to 87.50%. In contrast, the 32 × 24 configuration uses fewer set-index bits but provides higher associativity. Its 24 ways per set are sufficient to accommodate the conflicting cache lines in this workload, eliminating all L1D misses during the ROI. The absence of L2C misses across all configurations further indicates that the performance differences primarily arise from L1D conflict behavior.
- Cache latency. Changing associativity also affects the default cache latency in the simulator. While the hit latency remains constant at 2 cycles, the fill latency is 2 cycles for the 128 × 6 configuration and 3 cycles for the other two configurations. Therefore, the IPC improvement of the 128 × 6 configuration results from both fewer L1D misses and a shorter fill latency. However, their individual contributions cannot be isolated from the current results. For the 32 × 24 configuration, the longer fill latency has no significant impact because no L1D misses occur during the ROI.

**How can a working set smaller than the cache still miss frequently?** The trace cycles through only 16 blocks (1 KiB), against a 48 KiB L1D. All 16 blocks are 4 KiB apart, though, so they share the same set-index bits and compete for one set (64 sets) or two sets (128 sets). The other 63 or 126 sets stay unused. When more blocks map to a set than it has ways, a cyclic access order evicts every block just before its reuse under LRU. With 64 × 12, 16 blocks compete for 12 ways and the hit count is 64 in 22.2M loads, a 100% miss rate. These misses are not compulsory: the 20M warmup has touched every block many times, and the same blocks keep missing in the ROI. They are not capacity misses either: the footprint is 2% of the cache, and the 32 × 24 cache of the same capacity reaches a 0% miss rate. They are conflict misses. L2C has 2048 sets (index bits [16:6]), so it spreads the 16 blocks over different sets and serves every L1D miss as a hit (0 L2C misses).

**Which address bits select a set?** With 64 B lines, bits [5:0] are the block offset and the next log2(sets) bits form the set index: [11:6] for 64 sets, [12:6] for 128 sets, and [10:6] for 32 sets. With 4 KiB pages, bits [11:0] are the page offset, which is the same in the virtual and physical address. Blocks with matching page offsets therefore have identical bits [11:6]. For 64 and 32 sets the whole index lies inside the page offset, so all 16 blocks always map to the same set, wherever their pages are placed. For 128 sets, index bit 12 comes from the physical frame number, so the 16 blocks split between two sets (8 per set) depending on page placement. Each set then has 8 blocks for 6 ways, which still exceeds associativity. The measured 87.50% miss rate (2,777,792 hits = exactly 1/8 of loads) shows that LRU retains only a small fraction of reuses. 128 × 6 is better than 64 × 12, but conflict misses still dominate.

**Does increasing ways always help when sets decrease? No.** 128 × 6 → 64 × 12 doubles the ways, but halving the sets also merges the two conflicting sets into one. That set receives 16 blocks instead of 8. The demand per set doubles while the ways double, so the configuration still overflows. The miss rate rises from 87.5% to 100%, and IPC drops from 0.6154 to 0.5294 (−14%). Part of this loss is latency: the 12-way L1D has a 3-cycle fill instead of 2. 64 × 12 → 32 × 24 helps a great deal, because 24 ways finally exceed the 16 conflicting blocks. All of them stay resident, there are 0 L1D misses, and L2C is never accessed. IPC rises to 1.5000 (2.83× the baseline). More ways only help once they cover the number of blocks that collide in one set. On a different trace, fewer sets could just as well create new conflicts.

**Which comparison best isolates mapping conflicts from latency?** 64 × 12 vs 32 × 24. Both have the same configured L1D latency (2/3) and the same L2C. The only difference is the number of ways available to the conflicting set, and the result moves from 100% to 0% misses and from 188.9M to 66.7M cycles. Removing 22.2M L2C-serviced misses saves ≈ 122M cycles (≈ 5.5 cycles per miss), and none of that difference can come from latency. The 128 × 6 vs 64 × 12 comparison is confounded: it changes the mapping (two sets vs one), the associativity, and the fill latency (2 vs 3) all at once.

### Summary

- On `cache-capacity`, the best tested allocation is **176 KiB L1D (256 × 11) + 1920 KiB L2C (2048 × 15)**, with IPC 1.4325. It holds the 96 KiB hot set while keeping a short 3/4 L1D latency. A larger L1D lowers the miss rate further, but its higher latency reduces IPC. L2C never misses in any configuration.
- On `cache-conflict`, the best organization is **32 × 24**, with IPC 1.5000 and 0 misses. The 16 page-offset-aligned blocks collide in one set, and only 24 ways can hold all of them. Performance did not improve for every modification: 64 × 12 is worse than 128 × 6, and C is worse than B despite fewer misses.

## Part 2

All Part 2 files are under folder `part2/`:

| Path | Content |
|-|-|
| `config/` | `part2_no.json`, `part2_next_line.json`, `part2_ip_stride.json` |
| `results/` | Original stdout (`<pf>_<workload>.txt`) and ChampSim JSON statistics (`<pf>_<workload>.json`) of all 6 runs |
| `csv/raw_counters.csv` | Raw counters, one row per workload/prefetcher pair |
| `csv/metrics.csv` | IPC, Accuracy, Coverage estimate and Speedup calculated from `raw_counters.csv` |

### Reproducible configurations

- **Platform**: the fixed shared evaluation platform (Part 1 baseline configuration).
- **ChampSim revision**: the same revision as Part 1.
- **Build** (for each configuration):
    ```bash
    ./config.sh part2/config/part2_<pf>.json
    make -j $(nproc)
    ```
- **Run** (20M warmup + 100M measurement; e.g. `ip_stride`):
    ```bash
    ./bin/champsim_ip_stride --json part2/results/ip_stride_sort.json \
        --warmup-instructions 20000000 --simulation-instructions 100000000 \
        traces/shell_sort.champsimtrace.xz > part2/results/ip_stride_sort.txt
    ./bin/champsim_ip_stride --json part2/results/ip_stride_gemm.json \
        --warmup-instructions 20000000 --simulation-instructions 100000000 \
        traces/gemm.champsimtrace.xz > part2/results/ip_stride_gemm.txt
    ```
    The other runs use `./bin/champsim_proj3_baseline` (`no_*`) and `./bin/champsim_next_line` (`next_line_*`) with the same traces and options.
- **Validity checks**: all 6 stdout files end with `ChampSim completed all CPUs`. Every run measures ≥ 100,000,000 instructions (100,000,001 for `shell_sort` and 100,000,004 for `gemm`).

### Counter extraction

All counters come from the ROI (simulation-phase) statistics only:

| Raw counter | Text log field (ROI section) | JSON field (`roi`) |
|-|-|-|
| `instructions` | `CPU 0 cumulative IPC: … instructions:` | `cores[0].instructions` |
| `cycles` | `CPU 0 cumulative IPC: … cycles:` | `cores[0].cycles` |
| `issued` | `cpu0->cpu0_L1D PREFETCH REQUESTED: … ISSUED:` | `cpu0_L1D["prefetch issued"]` |
| `useful` | `cpu0->cpu0_L1D PREFETCH REQUESTED: … USEFUL:` | `cpu0_L1D["useful prefetch"]` |
| `demand_misses` | `cpu0->cpu0_L1D LOAD … MISS:` + `cpu0->cpu0_L1D RFO … MISS:` | `cpu0_L1D.LOAD.miss + cpu0_L1D.RFO.miss` |

- `issued`, not `REQUESTED`, is used. `REQUESTED` counts every `prefetch_line()` call. `ISSUED` counts only the requests accepted into the L1D prefetch queue (`src/cache.cc`, `CACHE::prefetch_line`); a request is rejected when that queue is full.
- In this ChampSim version, `MISS` already includes `MISS_MERGE`, since `ACCESS = HIT + MISS`. Merged accesses are therefore kept in `demand_misses`, as the handout requires. PREFETCH, WRITE and TRANSLATION rows are excluded. RFO misses are 0 in every run.

**Raw counters** (`part2/csv/raw_counters.csv`):

|workload|prefetcher|instructions|cycles|issued|useful|demand_misses|
|-|-|-:|-:|-:|-:|-:|
|shell_sort|no|100000001|357217053|0|0|2291703|
|shell_sort|next_line|100000001|185196420|16822604|1103390|926811|
|shell_sort|ip_stride|100000001|313540471|565994|240645|1876431|
|gemm|no|100000004|117232040|0|0|271881|
|gemm|next_line|100000004|116958769|2464329|3325|270676|
|gemm|ip_stride|100000004|117232040|1|0|271881|

### Results

IPC = instructions / cycles. Accuracy = useful / issued. Coverage estimate = useful / (useful + demand_misses). Speedup = IPC_pf / IPC_no on the same workload. The `no` rows report Accuracy and Coverage as N/A, with Speedup 1. No other denominator is zero. (`part2/csv/metrics.csv` stores the same values as fractions.)

|Workload|Prefetcher|IPC|Accuracy|Coverage estimate|Speedup|
|-|-|-:|-:|-:|-:|
|shell_sort|no|0.2799|N/A|N/A|1.0000|
|shell_sort|next_line|0.5400|6.56%|54.35%|**1.9289**|
|shell_sort|ip_stride|0.3189|42.52%|11.37%|1.1393|
|gemm|no|0.8530|N/A|N/A|1.0000|
|gemm|next_line|0.8550|0.13%|1.21%|**1.0023**|
|gemm|ip_stride|0.8530|0.00% (0/1)|0.00%|1.0000|

Supporting L1D/L2C counters, also from the ROI section of the logs:

|Run|L1D LOAD miss|L1D PREFETCH access (hit in L1D)|L2C LOAD access|L2C PREFETCH access|L1D avg. miss latency|
|-|-:|-:|-:|-:|-:|
|sort / no|2,291,703|0|1,351,510|0|211.7|
|sort / next_line|926,811|16,822,612 (13,212,825)|248,120|1,204,484|145.2|
|sort / ip_stride|1,876,431|566,002 (250,394)|1,110,865|240,652|211.6|
|gemm / no|271,881|0|271,879|0|169.1|
|gemm / next_line|270,676|2,464,329 (2,189,407)|268,554|7,579|168.8|
|gemm / ip_stride|271,881|9 (9)|271,879|0|169.1|

L2C has (almost) no hits in any run: every L1D miss and every useful prefetch goes to DRAM. The main cost of an L1D miss on this platform is therefore DRAM latency (~200 cycles), and the gain comes almost entirely from L1D prefetching.

### Analysis

**shell_sort is prefetch-sensitive, and `next_line` wins by a wide margin.** Without prefetching, IPC is only 0.28. The L1D has 2.29M LOAD misses (MPKI 22.9), each of which waits ~212 cycles for DRAM. Shell sort's inner loops scan the array sequentially, so the next block is very likely to be used soon. `next_line` removes 60% of the demand misses (2.29M → 0.93M) and cuts L2C demand loads by 82%. The average L1D miss latency falls from 211.7 to 145.2 cycles, because many remaining misses merge with prefetches already in flight. Cycles drop by 48%, a 1.93× speedup.

**Accuracy is misleading for `next_line`.** Its Accuracy is only 6.6%, yet it is by far the best prefetcher. `next_line` sends a request on every L1D access, and 78.5% of the issued prefetches (13.2M of 16.8M) find the block already in L1D. These redundant prefetches cost L1D queue/tag bandwidth but create no memory traffic, and they can never be counted as useful. Only 1.20M prefetches actually reach L2C, and 1.10M of them are useful (≈ 92% if counted at that level). The Coverage estimate of 54% matches the 60% drop in demand misses much better than Accuracy does.

**`ip_stride` is accurate but trains rarely on shell_sort.** Its Accuracy is 42.5%: almost every prefetch that left L1D for L2C was used (240,645 useful out of 240,652 L2C prefetch accesses, 6 useless). But it issued only 566K prefetches, 30× fewer than `next_line`, so it covers only 11% of the misses (2.29M → 1.88M) and gives a 1.14× speedup. The reason lies in the implementation. A table entry is updated on every access by an IP, and strides are measured in cache blocks. A load that walks an array element by element produces the stride sequence 0, 0, …, 0, +1, 0, …, so two consecutive equal non-zero strides (the trigger condition) are rare. It triggers only for IPs whose consecutive accesses jump by a constant number of blocks, for example the large-gap comparisons in early shell-sort passes. Even then the lookahead stays within the 4 KiB page and has degree 3. In short, `ip_stride` has high precision and low coverage, while `next_line` has low precision and high coverage. On a sequential, DRAM-bound workload, coverage matters much more.

**gemm is not prefetch-sensitive on this platform.** The L1D LOAD miss rate is only 0.96% (271,881 misses in 28.26M loads, MPKI 2.7). The 48 KiB L1D already captures most of the reuse in the measured window, and IPC (0.853) is limited by the core rather than by memory. Neither prefetcher changes much:
- `next_line` issues 2.46M prefetches, but 88.8% already hit in L1D. Of the 7,579 that reach L2C, 3,325 are useful, so Accuracy is 0.13% and Coverage 1.2%. It removes about 1.2K demand misses and saves 273K cycles, a speedup of 1.0023.
- `ip_stride` trains once in the whole window: 482 requests, of which only 1 was issued. The other 481 were retries rejected because the L1D prefetch queue was full, since `ip_stride` retries a failed prefetch every cycle. That prefetch hit in L1D and was not useful. Its counters and cycle count are identical to `no` (Speedup exactly 1.0000). The few misses gemm does have do not come from IPs with a repeating non-zero block stride, so the prefetcher is never activated.

### Summary

- `next_line` is the best L1D prefetcher on both workloads: 1.93× on shell_sort and 1.002× on gemm. `ip_stride` gives 1.14× on shell_sort and 1.00× on gemm.
- Accuracy and Coverage must be read together with Speedup. `next_line` has the lowest Accuracy but the highest Coverage and Speedup, because most of its "inaccurate" prefetches are redundant L1D hits that cost no memory bandwidth. `ip_stride` is precise but covers too few misses to matter.
- A prefetcher only helps when the workload is miss-bound. shell_sort spends most of its time waiting on DRAM, so it benefits a lot. gemm misses on fewer than 1% of loads, so no prefetcher can make it noticeably faster.
- These observations motivate Part 3: a prefetcher that keeps `next_line`'s coverage on sequential streams while filtering redundant requests (such as prefetches for blocks already in L1D), and that can also capture patterns `ip_stride` misses, such as per-page delta patterns.
