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

## Part 3

### Task 1: Paper Summary — Hyperion

*Reference: Yujie Cui, Wei Chen, Xu Cheng, and Jiangfang Yi. 2024. Hyperion: A Highly Effective Page and PC Based Delta Prefetcher. ACM Trans. Archit. Code Optim. (TACO), Vol. 21, No. 4, Article 68 (Nov. 2024).*

#### 1. Background and Motivation

Modern processors face a wide processor–memory speed gap where each DRAM access can stall execution for hundreds of cycles. Deploying hardware prefetchers at the **L1D cache** offers the greatest latency-hiding potential because L1D observes unfiltered accesses and virtual addresses; however, L1D also enforces tight **storage, bandwidth, and accuracy** constraints, as inaccurate prefetches pollute the small cache and waste bandwidth.

Existing L1D prefetchers suffer from clear limitations across accuracy, coverage, timeliness, and storage:
- **Stride prefetchers** (IP-stride, SPP, IPCP) track consecutive address differences or stride signatures per PC, but miss irregular/non-consecutive patterns or ignore timeliness (IPCP's global stream component also issues many inaccurate prefetches).
- **Spatial bit-map prefetchers** (SMS, Bingo, PMP) record per-region access bit vectors, incurring large metadata storage (or, in PMP, coarse first-access offset merging that hurts accuracy on irregular workloads) and lacking timeliness awareness.
- **Global delta prefetchers** (Sandbox, BOP, MLOP) learn address differences (*deltas*) between current and any earlier accesses globally. Although BOP adds timeliness via a Recent Request Table and MLOP uses multiple lookahead steps, global deltas cannot separate interleaved streams across PCs or regions, and BOP assumes uniform fetch latency despite variable PQ/MSHR contention.
- **Single-context local delta prefetchers** improve accuracy by training timely deltas per local context: Berti_DPC3 freezes a single per-page delta on eviction (failing on interleaved page patterns), while **Berti** learns multiple timely deltas per PC from measured fetch latency. However, Berti still misses L1D coverage in two key cases: (1) **irregular PCs accessing regular per-page layouts** (e.g., pointer-chasing in `605.mcf_s-484B`, where a PC jumps across nodes while each page shows repeating strides), and (2) **many distinct PCs touching a few pages** (e.g., `607.cactuBSSN_s-2421B`, where 1,778 PCs access 172 pages, thrashing PC tables).

Evaluating 1-, 2-, and 3-context delta prefetchers across 90 memory-intensive SPEC CPU2006/2017 traces, the authors show that coarse contexts (`global`, `offset`) lose 17–18% accuracy, while overly fine contexts (`PC+offset`, `page+offset`, `PC+page`) disperse confidence and lose 12–23% coverage. Guided by two principles—high accuracy in at least one context and **low correlation** between contexts—combining **PC and Page** yields the highest L1D coverage (**61%**) with high accuracy (**83%**), whereas adding a third context (`global`) gives no coverage gain and lowers accuracy.

#### 2. Core Design and Mechanisms

Hyperion concurrently trains timely deltas from **both individual PCs and memory pages** in **4.43 KB** of per-core storage, using **32 KB logical pages** (8× the 4 KB OS page) to exploit pattern similarity across adjacent virtual pages.

**Timeliness-Aware Delta Training.** Adapting Berti's variable-latency measurement, Hyperion adds a 16-bit timestamp to each PQ and MSHR entry and a 12-bit latency field to each L1D line. Demand misses record their timestamp in the MSHR; prefetches record their issue timestamp in the PQ and transfer it to the MSHR on an L1D miss. Upon L1D fill, $\text{lat} = T_{\text{fill}} - T_{\text{start}}$ is stored in the line. On a demand fill—or the first hit to a prefetched line (its true demand time)—Hyperion computes the latest timely trigger time $T_c = T_{\text{demand}} - \text{lat}$, scans the History Table for entries with timestamp $\le T_c$ under the same PC and logical page, and computes timely deltas $A_{\text{miss}} - A_{\text{prev}}$.

**Metadata Structures (4.43 KB total):**
1. **History Table (1.49 KB):** Records addresses and timestamps of potential misses (demand misses and first hits on prefetched lines). Comparing three designs—**Two-Table** (1.49 KB, 50.10% speedup), **DiGHB** (256-entry FIFO GHB with `PC_next`/`page_next` links + `PCiT`/`VPNiT`, 2.20 KB, 49.74%), and **aDiGHB** (adds reverse `iPCT` to drop PC from GHB, 1.92 KB, 49.74%)—Hyperion adopts **Two-Table** for lowest storage, lowest lookup latency, and highest speedup: a 16-entry fully associative **PCHT** (8 entries × 24-bit address + 16-bit timestamp) and a 2-set, 16-way **PageHT** (32 entries × 8 histories of 9-bit page offset + 16-bit timestamp).
2. **Unified Delta Table — U.DT (1.50 KB):** A 5-set, 16-way table using **set-level cache partitioning** (Set 0 for PCs; Sets 1–4 for logical pages via index remapping) to prevent cross-context eviction. Each entry stores a 10-bit tag, 4-bit `total_cnt`, 4-bit LRU, and 8 `(13-bit delta, 4-bit local_cnt)` pairs (up to 16 candidate deltas per PC+VPN lookup). Confidence is $\text{local\_cnt}/\text{total\_cnt}$; halving all counters on overflow preserves stable patterns; lookups require $\text{total\_cnt} > \text{max}/2$ to filter small-sample noise; insertions evict the lowest-confidence delta.
3. **Prefetch Buffer — PB (0.23 KB):** A 32-entry FIFO buffering `(57-bit target address, 1-bit fill level)` when PQ is full; when PB is full, only L1D-targeted prefetches are admitted.
4. **Extended Fields & Counters (1.21 KB):** PQ/MSHR timestamps and L1D line latencies (1.19 KB), plus 64-bit `pf_useful_cnt` and `pf_useless_cnt` (0.02 KB).

**Confidence-Gated Issuing & Dynamic Throttling.** On a potential miss, Hyperion merges and sorts PC and Page deltas by confidence and issues up to **12 prefetches** (highest confidence first). Fill level is controlled by two thresholds: $\text{conf} \ge 0.8$ fills **L1D**, and $0.2 \le \text{conf} < 0.8$ fills **L2C**. Every 10,000 cycles, Hyperion computes real-time L1D accuracy; if it drops below **0.6**, all L1D-bound prefetches are dynamically demoted to L2C to avoid L1D pollution.

**Four Operational Flows:**
- *Flow 1 (L1D miss):* Record timestamp in MSHR (or transfer from PQ on prefetch miss); for demand misses, update History Table, query U.DT, and issue up to 12 prefetches to PQ (or buffer in PB).
- *Flow 2 (L1D fill):* Compute and store fetch latency in the L1D line; for demand fills, learn timely deltas from History Table and update U.DT.
- *Flow 3 (First hit on a prefetched L1D line):* Read stored latency, learn timely deltas, update U.DT and History Table, then query U.DT and issue prefetches.
- *Flow 4 (Subsequent non-prefetch demand hit):* Drain buffered prefetches from PB into PQ.

Across 126 memory-intensive traces (SPEC CPU2006/2017, GAP, PARSEC), Hyperion delivers **50.1% geomean speedup** over no-prefetching (+5.0% over Berti, +7.8% over IPCP, +9.4% over MLOP), **92.4% L1D accuracy**, and **51.9% L1D / 63.0% L2C / 67.5% LLC coverage**.

#### 3. Design Insights for Custom Prefetcher Design

1. **Complementary contexts outperform single-context scaling:** Pairing low-correlation PC and Page histories captures both cross-page PC strides and per-page/multi-PC streams—quadrupling Berti's tables (6.5 KB) still fails on `cactuBSSN`. Combining PC and Page predictors directly bridges the Part 2 gap between `ip_stride` (high accuracy, low coverage) and `next_line` (high coverage, high redundancy).
2. **Direct latency measurement enables self-tuning timeliness:** Recording request/fill timestamps via `intern_->current_time` and `intern_->clock_period` in module-owned tables lets a prefetcher adapt its lookahead deltas to L2C vs. DRAM latency and queue contention without altering cache hardware.
3. **Confidence-gated placement and accuracy throttling balance coverage and bandwidth:** Demoting medium-confidence or low-accuracy prefetches to L2C (`fill_this_level = false`) protects the 48 KiB L1D. However, Hyperion's higher memory traffic on irregular workloads (GAP, average NMT 130.2%, hurting homogeneous multi-core GAP) shows that bounding degree, filtering redundant/in-flight requests, and tuning L2C thresholds are essential on our bandwidth-constrained L1D→L2C→DRAM platform.
4. **Practical simplifications for ChampSim:** Using 16–32 KB logical pages improves cross-page coverage, while separate module-owned PC/Page tables, timestamp maps, and duplicate filtering retain Hyperion's algorithmic strengths without hardware-compression complexity (DiGHB or set-partitioned U.DT).

### Task 2: Custom Prefetcher Design, Implementation, and Evaluation

#### 1. Design and implementation

Part 2 left two questions open. Can a stream prefetcher learn a stride when several consecutive loads hit the same line? Can it keep the benefit of `next_line` on a sequential scan without sending the same volume of requests on unrelated streams? The final design (v37) learns from **changes of cache line** and controls the next-line fallback separately for each load PC.

Like Hyperion, v37 records both PC and page histories and uses measured fill latency to decide how early to issue. The course L1D supplies physical addresses. v37 therefore uses 4 KiB physical pages and learns recurring page transitions. It adjusts the distance and number of requests, with every accepted prefetch targeting L1D. Hyperion also chooses between L1D and L2C and learns timely deltas by searching older accesses.

| Module state | Entries | Information used for prediction |
|---|---:|---|
| PC and page histories | 1,024 + 256 | Last line and cycle, two deltas, confidence, interval, fill latency and feedback. The PC history also tracks run length and next-line penalties. |
| Delta transitions | 1,024 | A PC and its last nonzero delta select a likely next delta. |
| Page links | 16,384 | A PC and source page select the observed destination line, step and confidence. |
| Line successors | 65,536 | A PC and source line select a recurring target and confidence. |
| Line tracking and resident slots | 8,192 + 768 | Request time, owner and state by line, plus the line occupying each L1D set and way. |

**Learning.** On a LOAD, `prefetcher_cache_operate` converts the address to a 64-byte line number. It skips training on retries of tracked outstanding demands. A tag mismatch or a gap of 4,096 cycles since the last line change resets the corresponding history. Outstanding line records expire after 1,024 cycles. For example, the sequence 10, 10, 11, 11, 12 produces the two deltas +1, +1. The second +1 is enough to predict 13 within the page. In contrast, the zero deltas interrupt the sequence seen by `ip_stride`. Each history also tests for alternating steps, such as +1, +3, +1, +3. When the PC lacks a stride or alternating prediction, a confident delta transition can supply one target. The more confident of the PC and page predictions wins, with ties going to the PC.

**Choosing targets.** On a miss or a useful prefetch hit, a weak PC stride can give way to a recurring sequence of lines. The predictor follows up to seven confirmed links, issues at most two new requests and stops if a target maps to the same set as the current or triggering line. A separate path recognizes sequential runs. It can issue up to three requests on the first line and stop at a learned end for runs of 3–16 lines. For a stable small stride approaching a page boundary, two matching observations of a page transition let the predictor continue at the learned destination.

**Timing and congestion.** The fill callback measures elapsed cache cycles using `intern_->current_time` and `intern_->clock_period`. The stride path estimates the distance as one plus the smoothed fill latency divided by the interval between line changes. It combines this estimate with feedback and normally searches 9–16 steps for reliable streams or 1–2 for weaker ones. The predictor skips resident and outstanding targets, fills the nearest gaps first and issues at most four requests. Queue and MSHR pressure reduce the budget. A rejected request creates no pending entry. The fill callback tracks evictions by set and way and checks for bypass before indexing the array. Both callbacks return the incoming metadata. Predictor state persists across warmup.

**Next-line fallback.** A tracked request in flight blocks a duplicate. A next-line hit on a resident line can refresh its LRU position in this ChampSim revision, so v37 permits that request. An unused next-line fill evicted from L1D raises the issuing PC's penalty by one. A useful hit or demand catching up to a pending prefetch lowers it by two. At a penalty of six, v37 starts spacing out new next-line probes. The interval doubles from 4,096 to at most 65,536 cycles as the penalty rises to ten. This keeps a way to detect a change in the access pattern.

#### 2. Reproduction and measurement

All files for this part are under `part3/`. The two-page `Paper_Summary.pdf` contains Task 1. The source is in `prefetcher/my_prefetcher/`. All eight comparisons were rerun on the course ChampSim revision `20d44ed8c8fe0252b1ebafecd2d98d4c917ae403`, including the six Part 2 baselines. The four files under `config/` differ only in executable name and L1D prefetcher. Each run starts at the beginning of its trace and uses 20 million warmup instructions followed by at least 100 million measured instructions.

To reproduce the runs, place `part3/` in a clean course ChampSim root alongside `traces/` and the supplied `lab3-auto-run.py`. Run the following commands from that root. The course runner checks its own cached `next_line` results and generates a separate executable name.

```bash
cp part3/prefetcher/my_prefetcher/my_prefetcher.{h,cc} prefetcher/my_prefetcher/
mkdir -p results
for pf in no next_line ip_stride my_prefetcher; do
    cfg="part3/config/part2_${pf}.json"
    if [ "$pf" = my_prefetcher ]; then cfg=part3/config/part3_my_prefetcher.json; fi
    exe="champsim_$pf"
    if [ "$pf" = no ]; then exe=champsim_proj3_baseline; fi
    ./config.sh --no-compile-all-modules "$cfg"
    make -j12 "bin/$exe"
    for wl in shell_sort gemm; do
        out="results/${pf}_${wl#shell_}"
        "./bin/$exe" --json "$out.json" --warmup-instructions 20000000 \
            --simulation-instructions 100000000 "traces/$wl.champsimtrace.xz" > "$out.txt"
    done
done
python3 lab3-auto-run.py --config part3/lab3_config.json --max-worker 16 \
    --build-jobs 14 --output-file local-result.json
```

The submitted `results/` contains the eight original stdout logs and native JSON files. Running `python3 part3/calculate.py` checks completion, measurement length and agreement between stdout and JSON, then regenerates the comparison and scoring CSVs from the submitted logs. It reads instructions and cycles from `roi.cores[0]`, and issued and useful requests from `roi.cpu0_L1D` using `prefetch issued` and `useful prefetch`. Demand misses are the sum of LOAD and RFO misses, including merges. The module's internal diagnostics include warmup and are excluded from these calculations.

#### 3. Results on the two required workloads

The eight sets of integer counters are in `csv/raw_counters.csv`. The two new prefetcher measurements are shown below. The CPU can retire several instructions in its last cycle, so each IPC uses the actual instruction count.

| Workload | Instructions | Cycles | Issued | Useful | Demand misses |
|---|---:|---:|---:|---:|---:|
| shell_sort | 100,000,000 | 145,511,859 | 7,571,890 | 1,200,014 | 216,250 |
| gemm | 100,000,004 | 87,159,527 | 794,997 | 181,621 | 92,536 |

IPC equals instructions divided by cycles. Accuracy is useful / issued. Coverage estimates useful / (useful + demand misses). Speedup divides each IPC by the **same workload's `no` IPC**. The CSV `csv/metrics.csv` stores the ratios as fractions. Accuracy and coverage are N/A for `no` or a zero denominator.

| Workload | L1D prefetcher | IPC | Accuracy | Coverage estimate | Speedup vs. no |
|---|---|---:|---:|---:|---:|
| shell_sort | no | 0.279942 | N/A | N/A | 1.000000 |
| shell_sort | next_line | 0.539967 | 6.56% | 54.35% | 1.928855 |
| shell_sort | ip_stride | 0.318938 | 42.52% | 11.37% | 1.139301 |
| shell_sort | **my_prefetcher** | 0.687229 | 15.85% | 84.73% | 2.454900 |
| gemm | no | 0.853009 | N/A | N/A | 1.000000 |
| gemm | next_line | 0.855002 | 0.13% | 1.21% | 1.002336 |
| gemm | ip_stride | 0.853009 | 0.00% | 0.00% | 1.000000 |
| gemm | **my_prefetcher** | 1.147322 | 22.85% | 66.25% | 1.345028 |

**Why ignoring zero strides matters.** To examine the input independently of the simulator, `python3 part3/trace_patterns.py traces` scans the next 100 million trace records after skipping 20 million. For each load PC it compares successive virtual line numbers in trace order. The first access by each PC is excluded from the same-line fraction. The last column counts +1 steps among changes of line. These are input patterns (`csv/trace_patterns.csv`). Store forwarding, address translation and out-of-order execution can change what L1D observes.

| Workload | Same line as previous access by this PC | Line changes | +1 among changes |
|---|---:|---:|---:|
| shell_sort | 89.26% | 4,179,791 | 62.53% |
| gemm | 98.61% | 543,512 | 99.61% |

**shell_sort.** A mix of sequential runs and larger jumps makes the next line a useful first guess. The stride and page predictors can look further ahead, while the fallback still covers the beginning of a run. Compared with `next_line`, v37 issues 55.0% fewer requests and raises useful prefetches from 1,103,390 to 1,200,014. Demand misses fall from 926,811 to 216,250. ChampSim reports a higher average L1D miss latency (204 vs. 145.2 cycles). With fewer demand misses, total cycles still fall from 185.20 million to 145.51 million. The 42.52% accuracy of `ip_stride` is higher, but its 11.37% coverage leaves most misses exposed.

**gemm.** The small improvement in Part 2 was specific to the two baseline predictors. Consecutive nonzero strides are rare in the raw stream because the same line recurs so often. After collapsing these repetitions, 541,390 of 543,512 line changes advance by one. This is a good case for continuing a confirmed stream several lines ahead. While `next_line` sends 2,464,329 requests for only 3,325 useful prefetches, v37 sends 794,997 for 181,621 useful ones. L2C demand loads fall from 268,554 to 90,258 and L2C prefetch accesses rise from 7,579 to 183,284. This shift from demand loads to prefetches is consistent with fetching the data earlier. Even the low baseline miss rate leaves enough costly misses for a 1.3450× speedup over `no`.

Coverage is an estimate. A demand can merge with an outstanding prefetch and count as both a miss and a useful prefetch. For example, v37's 84.73% coverage on `shell_sort` differs from the observed reduction in demand misses relative to `no` (90.56%).

#### 4. Local performance and online self-test

The scoring reference is **`next_line`**. For each trace, the ratio is custom IPC divided by next-line IPC. The geometric mean of the two required workloads alone is **1.306851×**. The course script weights all 16 local traces equally and computes the geometric mean from unrounded ratios.

| Trace | next_line IPC | v37 IPC | Ratio to next_line |
|---|---:|---:|---:|
| `shell_sort` | 0.539967 | 0.687229 | 1.272724 |
| `gemm` | 0.855002 | 1.147322 | 1.341893 |
| `cache-10` | 1.442330 | 1.589991 | 1.102377 |
| `cache-11-1` | 1.137654 | 1.140351 | 1.002371 |
| `cache-11-2` | 0.169099 | 0.187958 | 1.111523 |
| `cache-1` | 1.207456 | 1.422022 | 1.177701 |
| `cache-2` | 0.852244 | 0.852634 | 1.000458 |
| `cache-3` | 0.250003 | 0.616915 | 2.467628 |
| `cache-4` | 0.284096 | 0.294767 | 1.037562 |
| `cache-5` | 1.002411 | 1.013708 | 1.011270 |
| `cache-6` | 1.029560 | 1.112755 | 1.080806 |
| `cache-7` | 1.101668 | 1.275215 | 1.157531 |
| `cache-8` | 0.986343 | 0.999688 | 1.013530 |
| `cache-9` | 0.962969 | 0.999630 | 1.038071 |
| `603.bwaves_s-1080B` | 1.188807 | 1.188976 | 1.000143 |
| `654.roms_s-1021B` | 0.892804 | 0.895189 | 1.002672 |
| **16-trace geometric mean** | | | **1.142663** |

v37 improves IPC on all 16 local traces. The local score is **114.266267** (100 times the geometric mean), above the qualification threshold of 100. The course runner's `local-result.json` records the original counts and score. The generated configurations and native logs for both sides are in `local/`, with per-trace ratios in `csv/next_line_ratios.csv`.

The gain depends strongly on the workload. On `cache-3`, L2C LOAD misses fall from 5,349,468 to 450,064 and L2C prefetch misses from 5,320,695 to 100,628. Average L1D miss latency falls from 149.4 to 22.42 cycles. On `603.bwaves_s-1080B`, the baseline already has just 820 L1D LOAD misses in 100 million instructions, leaving little opportunity to improve IPC.

The online self-test for v37 returned **109.484067**. The platform exposed only the total score. The traces `603.bwaves_s-1080B` and `654.roms_s-1021B` are shared with the local suite, so per-trace online speedups and the final rank remain unknown. The submitted source omits one diagnostic counter and its printout. Prediction and feedback logic are unchanged. Four short checks on `shell_sort`, `gemm`, `cache-1` and `cache-11-2` produced identical native JSON in both builds. All full local v37 measurements use the submitted code.

#### 5. Limitations and improvements

The line-successor table needs a repeated path. An unpredictable branch after the same source line can give competing successors, and the direct-mapped tables can discard useful history on a collision. Long probe intervals can also delay recovery when a PC switches from irregular to sequential accesses. Two separate experiments could test a smaller two-way successor table and a shorter probe interval after several consecutive forward steps. The 65,536 successor entries alone hold three 64-bit identifiers each, or 1.5 MiB before confidence and padding. The implementation prioritizes simulated performance and would need substantial compression to approach Hyperion's 4.43 KB hardware budget.

## Part 4

### Cache-Aware Optimization of a Telemetry Analysis Program

The final [student.cc](part4/student.cc) completed the task in **29,483,450 cycles**, compared with **242,622,148 cycles** for the reference. This gives an **8.2291×** complete-task speedup.

#### 1. Optimization design

**Baseline (`reference`).** The official input uses 512 time samples, 64 devices, 16 channels, seed 123 and the `stress` pattern. The array layout is `[time][device][channel]`. Advancing time in the innermost loop produces a 4,096-byte stride. Successive rows compete for the same 12-way L1D set, and a line's other 15 channels remain unused until later passes. Each intermediate array alone occupies the entire 2 MiB L2.

**Version 1 — blocked pipeline (`b8`, `b16`, `b64`).** Process B devices together, advance in time and expand the 16 independent channel calculations to consume consecutive data. The first three stages use four-row circular buffers. The last stage writes directly into the filtered output, then `summarize()` reads the output. Only B changes in the controlled sweep. B = 8 tests a small block, B = 16 matches one report group and B = 64 spans the fleet.

**Version 2 — fused reporting (`compact`).** Keep the 16-device block from `b16` so each block produces one group report. Use ordinary channel loops and accumulate risk while writing each filtered reading. This removes a separate scan of 1.95 MiB of output. The comparison with `b16` measures the combined effect of the loop and reporting changes.

#### 2. Correctness

Both versions call `condition()` with the prescribed four samples, signed 64-bit accumulation, truncation toward zero and per-stage clamping. Stages start at times 3, 6, 9 and 12. A write to slot `t % 4` replaces time `t − 4`, already outside the four-point window. Each block handles only the remaining valid devices. The final version sums the absolute values of all 16 channels, applies the strict alert threshold using the global device index and stores each group's total, alert count and peak.

All four optimized runs passed the 37 course checks. The driver verified the complete filtered array and every report field on each official run. The common checksum was `14002531831078925779`. See [final check](part4/results/final.check.log) and the three `b*.check.log` files in [results](part4/results/).

#### 3. Configuration and reproduction

ChampSim revision `20d44ed8c8fe0252b1ebafecd2d98d4c917ae403`, g++ 11.4.0 and Pin 4.3 build 99850 were used with the supplied [Makefile](part4/Makefile) and [fixed configuration](part4/part4_config.json). The machine has one 4 GHz core, 32 KiB L1I, 48 KiB 12-way L1D with `next_line`, 2 MiB 16-way L2, 64-byte lines and no LLC. All computation, temporary storage and report construction remain inside the measured call.

Run the following in a clean copy of [part4](part4/) containing the submitted sources, without the existing results or traces. The original working directory was `/ChampSim/part4-starter`. The first block builds the tools and both submitted programs.

```bash
export CHAMPSIM_ROOT=/ChampSim
export PIN_ROOT=/pin-external-4.3-99850-gce5652921-gcc-linux
export PART4_ROOT="$PWD"
make -C tracer PIN_ROOT="$PIN_ROOT"
cd "$CHAMPSIM_ROOT"
./config.sh --no-compile-all-modules "$PART4_ROOT/part4_config.json"
make -j8
cd "$PART4_ROOT"
make -j2
make check
mkdir -p traces results
```

The following commands reconstruct Version 1 from the submitted `student.cc` using its unchanged ring and stage code. Each build has a separate directory. Version 2 uses the submitted source unchanged.

```bash
for v in b8 b16 b64 compact; do
  d=work/$v
  mkdir -p "$d"
  cp Makefile driver.cc reference.cc telemetry.h student.cc "$d/"
  if [ "$v" != compact ]; then
    {
      sed -n "2s/cstdlib/utility/;6s/16/${v#b}/;1,8p" student.cc
      cat <<'CPP'
// For a fixed stage and device the 16 independent channels have constant limits.
template<std::size_t S, std::size_t... C>
inline void filter_device(std::int32_t* dst, const std::int32_t* p0,
                          const std::int32_t* p1, const std::int32_t* p2,
                          const std::int32_t* p3, std::index_sequence<C...>)
{
  ((dst[C] = condition(p0[C], p1[C], p2[C], p3[C], S, C)), ...);
}

template<std::size_t S>
inline void filter_row(std::size_t count, std::int32_t* dst, const std::int32_t* p0,
                       const std::int32_t* p1, const std::int32_t* p2, const std::int32_t* p3)
{
  for (std::size_t i = 0; i < count; i += channels)
    filter_device<S>(dst+i, p0+i, p1+i, p2+i, p3+i, std::make_index_sequence<channels>{});
CPP
      sed -n '15,27p;30,38p' student.cc
      cat <<'CPP'
      if (t >= first_output)
        c.consume<3>(t, count, output.filtered.data() + (t-first_output)*stride + d*channels);
    }
  }
  summarize(input, output);
}
} // namespace telemetry
CPP
    } > "$d/student.cc"
  fi
  make -C "$d" check
done
```

Each row name maps to `results/<name>.stats.json` and `results/<name>.log`. The [traces directory](part4/traces/) contains the reference and final captures, metadata and logs. Each simulation uses its own complete ROI length with zero warmup, excluding the 8,192 lookahead records. Retired counts matched the requested lengths in all five simulations.

```bash
for v in reference b8 b16 b64 compact; do
  bin=work/$v/bin/telemetry_student
  if [ "$v" = reference ]; then bin=bin/telemetry_reference; fi
  trace=traces/$v.champsimtrace.xz
  python3 capture_trace.py --pin-root "$PIN_ROOT" --tracer tracer/obj-intel64/champsim_tracer.so --output "$trace" -- "./$bin" --times 512 --devices 64 --seed 123 --pattern stress
  n=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["roi_instructions"])' "$trace.json")
  "$CHAMPSIM_ROOT/bin/champsim_part4" --warmup-instructions 0 --simulation-instructions "$n" --json "results/$v.stats.json" "$trace" > "results/$v.log"
done
```

#### 4. Complete-task results

The calculations use only the `Simulation` phase's `roi` object. The requested length comes from `roi_instructions` in the capture metadata. The retired count, cycles and conditional prediction errors come from `cores[0].instructions`, `cores[0].cycles` and `cores[0].mispredict.BRANCH_CONDITIONAL`. IPC is retired instructions divided by cycles. **Task speedup = reference cycles / version cycles**.

| Version | ROI length | Retired | Cycles | IPC | Conditional errors | Speedup |
|---|---:|---:|---:|---:|---:|---:|
| `reference` | 56,993,493 | 56,993,493 | 242,622,148 | 0.235 | 39,015 | **1.0000×** |
| `b8` | 45,278,194 | 45,278,194 | 34,055,919 | 1.330 | 457,426 | **7.1242×** |
| `b16` | 45,104,434 | 45,104,434 | 35,350,801 | 1.276 | 451,496 | **6.8633×** |
| `b64` | 44,958,474 | 44,958,474 | 35,978,249 | 1.250 | 445,566 | **6.7436×** |
| `compact` | 63,384,690 | 63,384,690 | 29,483,450 | 2.150 | 40,138 | **8.2291×** |

#### 5. Cache and memory traffic

For `cpu0_L1D` and `cpu0_L2C`, the totals sum the `LOAD.hit` and `LOAD.miss` arrays. The native miss count includes merged misses. Miss rate is `miss / (hit + miss)`, with N/A for zero accesses. DRAM reads sum `RQ ROW_BUFFER_HIT` and `RQ ROW_BUFFER_MISS` across all `roi.DRAM` channels. These controller requests include traffic beyond demand loads. See [raw counters](part4/results/raw_counters.csv) and [calculated metrics](part4/results/metrics.csv).

| Version | L1D hits | L1D misses | L1D rate | L2 hits | L2 misses | L2 rate | DRAM reads |
|---|---:|---:|---:|---:|---:|---:|---:|
| `reference` | 3,706,571 | 5,231,590 | 58.531% | 259,266 | 1,852,456 | 87.723% | 5,892,329 |
| `b8` | 8,739,121 | 126,359 | 1.425% | 20 | 5,264 | 99.621% | 106,471 |
| `b16` | 8,700,590 | 128,515 | 1.456% | 1,743 | 3,200 | 64.738% | 101,329 |
| `b64` | 8,270,094 | 531,752 | 6.041% | 242,018 | 1,157 | 0.476% | 96,537 |
| `compact` | 8,429,245 | 99,177 | 1.163% | 460 | 32,742 | 98.615% | 73,027 |

#### 6. Working set and final choice

The three rings occupy 3 × 4 × B × 16 × 4 bytes. Four active input rows and one output row add approximately 5 × B cache lines. This gives estimated active footprints of **8.5, 17 and 68 KiB** for B = 8, 16 and 64. The first two fit within 48 KiB L1D by capacity. At B = 64 the rings alone fill L1D, leaving no space for the input and output.

Within Version 1, `b8` was fastest. Moving to `b16` reduced DRAM reads by 5,142 but cost 3.8% more cycles, so memory-controller traffic alone does not explain the ordering. At B = 64, L1D misses rose to 531,752 from 126,359 at B = 8. The L2 miss rate fell from 99.62% to 0.48%, yet L2 received 243,175 LOADs instead of 5,284. The larger block took 5.6% more cycles.

At the same block size, `compact` reduced DRAM reads from 101,329 to 73,027 relative to `b16`. Conditional mispredictions fell from 451,496 to 40,138. Higher IPC more than offset the increased instruction count. The final version used 13.4% fewer cycles than the fastest Version 1 setting and reduced DRAM reads by 98.76% relative to the baseline.
