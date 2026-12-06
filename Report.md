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

All Part 3 files are under folder `part3/` (with custom prefetcher source in `prefetcher/my_prefetcher/my_prefetcher.{h,cc}`):

| Path | Content |
|-|-|
| `config/part3_my_prefetcher.json` | ChampSim JSON configuration (identical to `lab3_config.json`, changing only `executable_name` and `L1D.prefetcher`) |
| `results/my_prefetcher_{sort,gemm}.{txt,json}` | Original stdout and ChampSim native JSON ROI statistics for the two required Part 3 runs |
| `results/local-result.json` | Detailed 16-trace `lab3-auto-run.py` evaluation output (20M warmup + 100M simulation) |
| `csv/raw_counters.csv` | Raw ROI counters for all 8 cases (6 reused Part 2 baseline runs + 2 new `my_prefetcher` runs) |
| `csv/metrics.csv` | Calculated IPC, Accuracy, Coverage estimate, and Speedup (relative to `no`) for all 8 cases |

#### 1. Architecture Overview and Design Motivation

Inspired by Hyperion (Task 1) and tailored to the exact microarchitectural characteristics of the course ChampSim platform, our custom L1D prefetcher (`prefetcher/my_prefetcher/my_prefetcher.{h,cc}`) is a **Physical-Address-Aware Enhanced Hyperion Hybrid Prefetcher** combining four coordinated components:
1. **Enhanced Dual-Context Timely Delta Engine (PC + 4 KiB Physical Page)** with fast-start two-stage stride ramp-up;
2. **Cross-Page Physical-Page Transition Table (`PTT`)** for verified physical-page transitions;
3. **High-Confidence Temporal Miss Correlator (`TCT`)** for irregular / pointer-chasing miss chains;
4. **Exact L1D Shadow & In-Flight Filter + Priority Prefetch Buffer (`PB`) + Real-Time Adaptive Feedback Control**.

Four concrete platform observations directly motivate these design choices:
1. **Physical addresses with randomized 4 KiB pages (`virtual_prefetch = false`, `vmem.randomization = 1`)**: In the course platform, L1D observes physical addresses while virtual-to-physical page frames are shuffled at initialization. Adjacent virtual pages are therefore *not* physically contiguous. Porting Hyperion's 32 KB logical pages or unconstrained cross-page deltas directly would inject random noise into delta tables and prefetch unrelated frames. We therefore restrict spatial delta learning strictly to **intra-4 KiB physical pages** ($\delta \in [-63, +63]\setminus\{0\}$) and bridge repeated page boundaries exclusively through a confidence-gated **Page Transition Table (`PTT`)**.
2. **Tight L1D tag/fill/PQ bandwidth (`MAX_TAG = 1`, `MAX_FILL = 1`, `PQ_SIZE = 8`)**: In Part 2, 78.5% of `next_line`'s issued prefetches on `shell_sort` and 88.8% on `gemm` already hit in L1D, wasting single-issue L1D tag-check bandwidth and PQ slots. Furthermore, when L1D MSHRs are full (`16/16`), prefetches stalled in `inflight_tag_check` can block demand loads. Maintaining an **exact `64 × 12` L1D shadow table**, an **in-flight demand/prefetch filter**, and **MSHR-aware PB deferral** eliminates redundant tag checks while keeping `internal_PQ` fed via `prefetcher_cycle_operate()`.
3. **2 MiB L2C with no prefetcher, backed directly by DRAM (no LLC)**: Every L2C miss incurs ~160–230 cycles of DRAM latency, whereas L2C has 4× the tag/fill bandwidth and 42× the capacity of L1D. Using `prefetch_line(pf_addr, false, 0)` to stage medium-confidence, far-lookahead, or throttled predictions directly into **L2C** hides DRAM latency with zero L1D pollution and zero L1D MSHR allocation. Conversely, when measured prefetch and demand latencies indicate L2C residency (`< 24` cycles), L2-only prefetches are suppressed so they do not waste L1D tag-check slots.
4. **Zero-stride corruption, table capacity, and MSHR-merge latency pitfalls**: Ignoring consecutive accesses to the same 64 B block fixes `ip_stride`'s failure on multi-element-per-line loops (`gemm`, `shell_sort`). Expanding PC/Page tables beyond Hyperion's 4.43 KB hardware-compressed budget (256 PCs, 256/512 Pages, history depth 24) prevents PC thrashing on multi-PC scientific workloads (e.g., `603.bwaves_s`). Finally, when a demand miss merges with an in-flight prefetch in MSHR, tracking the *original* prefetch issue timestamp prevents underestimating fetch latency and breaking timeliness calibration.

#### 2. Metadata Structures

All addresses are normalized consistently with `champsim::block_number{addr}`, `champsim::page_number{addr}`, and `champsim::page_offset{addr} / BLOCK_SIZE`. All timestamps and latencies use `intern_->current_time` divided by `intern_->clock_period` as the sole simulated clock source, and predictor state remains continuous across the warmup/measurement boundary.

| Structure | Organization & Capacity | Stored Fields & Purpose |
|-|-|-|
| `shadow_` | Exact L1D mirror (`NUM_SET × NUM_WAY = 64 × 12`, 768 lines) | `{valid, block_key, is_prefetch, used, engine, fetch_latency}` synchronized in `prefetcher_cache_fill` (skipping bypass `way == NUM_WAY`); provides exact L1D residency filtering, per-line fetch latency for Flow 3, and real-time L1D/per-engine accuracy accounting |
| `inflight_demand_` / `inflight_pf_` | Set-associative LRU: `16 × 4` (64) / `32 × 4` (128) | Records earliest demand-miss `(ip, demand_time)` and accepted L1D prefetch `(issue_time, engine, merged_useful)` (2,000-cycle stale expiry); prevents duplicate issues under OoO MLP and preserves full fetch latency on MSHR merges |
| `recent_l2_pf_` | Set-associative LRU: `64 × 8` (512 entries) | Tracks accepted L2-only prefetches `(block_key, issue_time, engine, used)` for 500-cycle deduplication and real-time L2C prefetch accuracy tracking |
| `pcht_` / `pageht_` | Set-associative LRU: `64 × 4` (256 PCs) / `64 × 4` (256 Pages) | Per-context 24-entry circular FIFO of potential-miss `(addr/offset, ts)` plus fast-start intra-page `(last_stride, stride_conf, avg_interval)` and `cross_page_streak` |
| `pcdt_` / `pagedt_` | Set-associative LRU: `64 × 4` (256 PCs) / `128 × 4` (512 Pages) | Hyperion-style delta tables storing `total_cnt` (max 16, halving on saturation, min 4 to query) and up to 16 `(delta ∈ [-63,+63]\{0}, local_cnt)` slots |
| `ptt_pc_` / `ptt_pg_` | Set-associative LRU: `256 × 4` (1,024) / `256 × 4` (1,024) | Records verified physical-page transitions `(PC, prev_page) -> (next_page, exit_offset, entry_offset, conf)` and `(prev_page, dir) -> (next_page, entry_offset, conf)` with 3-bit saturating confidence (`0..7`) |
| `tct_` | Set-associative LRU: `8192 × 4` (32,768 entries) | Markov miss-correlation table `prev_block -> (next_block, conf ∈ [0..7])` trained on cross-page or irregular-jump (`\|Δ\| > 4`) demand misses |
| `pb_` & Feedback State | 32-entry priority buffer + 10,000-cycle rolling accuracy/latency state | Buffers PQ-rejected candidates (120-cycle expiry, 3-cycle rejection backoff); maintains `rt_l1_acc_`, `rt_l2_acc_`, `rt_eng_acc_[4]`, `avg_fetch_lat_`, `avg_demand_lat_`, and `avg_pf_lat_` |

#### 3. Prediction, Training, and Issuing Algorithms

**Operational Flows (extending Hyperion's 4 Flows):**
- **Flow 1 (`prefetcher_cache_operate`, `LOAD` demand miss, `cache_hit == 0`):** Checks `inflight_pf_` (marking late-but-useful MSHR merges) and `recent_l2_pf_` (crediting useful L2-only prefetches), records the earliest `(ip, now)` in `inflight_demand_`, trains `tct_` if the miss jumped across a 4 KiB page or by `|Δ| > 4` blocks from the previous irregular miss, updates `pcht_`/`pageht_`/`ptt_*`, and invokes candidate generation.
- **Flow 2 (`prefetcher_cache_fill`):** Computes true fetch latency using `inflight_pf_->issue_time` if an L1D prefetch was already in flight (preserving full latency on MSHR merges) or `inflight_demand_->demand_time` otherwise, updates `avg_pf_lat_` / `avg_demand_lat_`, updates `shadow_[set][way]` (accounting for unused prefetch evictions), and for demand fills (`prefetch == 0`) triggers timely delta training from `pcht_` and `pageht_`.
- **Flow 3 (`prefetcher_cache_operate`, `cache_hit && useful_prefetch`):** Credits L1D/engine usefulness in `shadow_`, retrieves stored `fetch_latency`, trains timely deltas first, then updates `pcht_`/`pageht_`/`ptt_*` (and continues `tct_` chain state if triggered by `ENG_TCT`), and generates new candidates.
- **Flow 4 (`prefetcher_cache_operate`, non-prefetch hit) & `prefetcher_cycle_operate()`:** Skips table pollution and drains up to 1–2 highest-priority valid entries from `pb_` when `mshr_occ < 0.93` and backoff has elapsed.

**Timely Delta Training & Multi-Engine Candidate Generation:**
1. **Timely intra-page delta learning:** Given `(block_key, page_key, ip, demand_time, lat)`, scans `pcht_[ip]` and `pageht_[page_key]` newest-to-oldest for same-4 KiB-page entries satisfying `elapsed_cycles(h.ts, demand_time) >= lat`, collecting up to 4 distinct timely deltas (falling back to the 2 oldest same-page entries when even the oldest history is younger than `lat`, so rapid cold-page streams still learn immediately).
2. **Dual-context merge + two-stage stride ramp-up:** Merges confident deltas from `pcdt_` and `pagedt_` (`total_cnt >= 4`), granting a `+0.10` consensus bonus when both contexts agree. When `pcht_` or `pageht_` detects a steady intra-page stride (`stride_conf >= 2`), dynamically projects lookahead steps `1..total_deg` scaled by `avg_fetch_lat_ / avg_interval` (up to 8 near steps targeting L1D when `rt_l1_acc_ >= 0.80`, and steps `9..12` staged to L2C when DRAM-bound), eliminating cold-page startup misses.
3. **Cross-page `PTT` translation & chaining:** Any confident intra-page delta (`conf >= 0.45`) crossing `[0, 63]` queries `ptt_pc_` / `ptt_pg_` (`conf >= 2`) to translate the overflow offset onto `next_page_key` instead of issuing an invalid cross-page physical address. For page-hopping PCs (`cross_page_streak >= 2`, e.g., large strides $\ge 4$ KiB) or accesses near `exit_offset`, `ptt_pc_` also chains up to 3 pages ahead.
4. **Walk-ahead `TCT` fallback:** On demand misses with sparse spatial coverage (`high_conf_spatial < 2`) or useful `ENG_TCT` hits, walks up to 6 Markov hops in `tct_` (`conf >= 2`), skipping blocks already in `shadow_`, `inflight_demand_`, or `inflight_pf_` so predictions stay ahead of the OoO MSHR window, emitting up to 4 targets (top 2 L1D-eligible, hops 3–4 L2C-only).
5. **Adaptive placement, filtering, and throttling:** Candidates are sorted by confidence (tie-broken by distance) and capped at 12 per trigger. Every 10,000 cycles, rolling L1D, L2C, and per-engine accuracies adjust `conf_l1` (`0.50` when `rt_l1_acc_ >= 0.80`, `0.65` normal, `0.80` when `< 0.65`, demoted to L2C when `< 0.48`) and `conf_l2` (`0.25` normal, raised up to `0.72` when `rt_l2_acc_ < 0.12`). Using `avg_pf_lat_` alongside `avg_demand_lat_` prevents successful L2C prefetching from falsely disabling itself when demand latency drops. Candidates already in L1D, `inflight_demand_`, `inflight_pf_`, or recent `recent_l2_pf_` are dropped before calling `prefetch_line()`; when `mshr_occ >= 0.93` or PQ rejects, candidates are buffered in `pb_`.

#### 4. Comparison with Existing Approaches

| Prefetcher | Context / Pattern Coverage | Timeliness & Fill-Level Control | Redundancy & Physical-Page Handling | Key Advantage / Trade-off |
|-|-|-|-|-|
| `next_line` | Fixed `+1` only | None (degree 1, always L1D) | None; blindly crosses 4 KiB physical pages | Simple sequential coverage, but massive L1D tag waste and severe degradation on non-sequential / random traces |
| `ip_stride` | Per-PC constant stride | Static degree 3, MSHR `< 0.5` L1/L2 switch | Checks 4 KiB page boundary; broken by zero strides | Very low coverage whenever multiple elements share a 64 B line or strides vary |
| Hyperion (Paper) | PC + 32 KB virtual page local deltas | Measured per-line latency; static `0.8`/`0.2` L1/L2 + `0.6` accuracy turn-off | 32 KB logical pages assume virtual addresses; small 16-PC table can thrash | High accuracy & strong dual-context coverage, but cross-page logic breaks under randomized physical pages and lacks irregular temporal coverage |
| **Proposed `my_prefetcher`** | **PC + 4 KiB Page timely deltas + Two-stage stride ramp + `PTT` + `TCT`** | **Measured latency (MSHR-merge-safe), adaptive L1/L2 thresholds, `avg_pf_lat_` L2 gate, per-engine feedback** | **Exact `64×12` L1D shadow + in-flight demand/PF/L2 filter; strict 4 KiB boundary unless verified by `PTT`** | **Unifies Hyperion's dual-context precision with physical-page safety, cross-page continuation, and high-confidence irregular prefetching** |

---

#### 5. Reproducible Configuration and Evaluation Methodology

- **ChampSim revision & platform**: Same course ChampSim revision (`6a89a74`) and fixed Part 2 shared evaluation platform (`L1I 32 KiB`, `L1D 48 KiB 64×12`, `L2C 2 MiB 2048×16 -> DRAM`, 20M warmup + 100M simulation).
- **Reused Part 2 baselines**: All 6 baseline runs (`no`, `next_line`, `ip_stride` on `shell_sort` and `gemm`) are reused directly from `part2/results/` under identical simulator revision, hardware configuration, traces, and 20M+100M window. Two new runs (`part3/results/my_prefetcher_{sort,gemm}.{txt,json}`) complete the 8-case comparison.
- **Build & run commands**:
  ```bash
  ./config.sh --no-compile-all-modules work_dirs/lab3/part3/config/part3_my_prefetcher.json
  make -j $(nproc) bin/champsim_my_prefetcher

  ./bin/champsim_my_prefetcher --json work_dirs/lab3/part3/results/my_prefetcher_sort.json \
      --warmup-instructions 20000000 --simulation-instructions 100000000 \
      traces/shell_sort.champsimtrace.xz > work_dirs/lab3/part3/results/my_prefetcher_sort.txt
  ./bin/champsim_my_prefetcher --json work_dirs/lab3/part3/results/my_prefetcher_gemm.json \
      --warmup-instructions 20000000 --simulation-instructions 100000000 \
      traces/gemm.champsimtrace.xz > work_dirs/lab3/part3/results/my_prefetcher_gemm.txt

  python3 lab3-auto-run.py --max-worker 8 --output-file local-result.json
  ```
- **Validity checks**: Both new runs finish with `ChampSim completed all CPUs`, measure $\ge 100{,}000{,}000$ ROI instructions (`100,000,000` on `shell_sort`, `100,000,004` on `gemm`), and their JSON and stdout ROI counters match identically.

#### 6. Evaluation Results on Required Workloads (`shell_sort` & `gemm`)

**Raw ROI Counters (`part3/csv/raw_counters.csv`, 6 Part 2 baselines reused + 2 Part 3 runs):**

| Workload | Prefetcher | Source | Instructions | Cycles | Issued | Useful | Demand Misses |
|-|-|-|-:|-:|-:|-:|-:|
| `shell_sort` | `no` | Reused (Part 2) | 100,000,001 | 357,217,053 | 0 | 0 | 2,291,703 |
| `shell_sort` | `next_line` | Reused (Part 2) | 100,000,001 | 185,196,420 | 16,822,604 | 1,103,390 | 926,811 |
| `shell_sort` | `ip_stride` | Reused (Part 2) | 100,000,001 | 313,540,471 | 565,994 | 240,645 | 1,876,431 |
| `shell_sort` | **`my_prefetcher`** | **New (Part 3)** | **100,000,000** | **129,669,652** | **1,605,546** | **1,272,726** | **125,558** |
| `gemm` | `no` | Reused (Part 2) | 100,000,004 | 117,232,040 | 0 | 0 | 271,881 |
| `gemm` | `next_line` | Reused (Part 2) | 100,000,004 | 116,958,769 | 2,464,329 | 3,325 | 270,676 |
| `gemm` | `ip_stride` | Reused (Part 2) | 100,000,004 | 117,232,040 | 1 | 0 | 271,881 |
| `gemm` | **`my_prefetcher`** | **New (Part 3)** | **100,000,004** | **76,045,900** | **461,550** | **195,614** | **76,848** |

**Calculated Metrics (`part3/csv/metrics.csv`, Speedup relative to `no`):**

| Workload | Prefetcher | IPC | Accuracy | Coverage Estimate | Speedup (vs. `no`) | IPC Ratio (vs. `next_line`) |
|-|-|-:|-:|-:|-:|-:|
| `shell_sort` | `no` | 0.2799 | N/A | N/A | 1.0000 | 0.5184 |
| `shell_sort` | `next_line` | 0.5400 | 6.56% | 54.35% | 1.9289 | 1.0000 |
| `shell_sort` | `ip_stride` | 0.3189 | 42.52% | 11.37% | 1.1393 | 0.5907 |
| `shell_sort` | **`my_prefetcher`** | **0.7712** | **79.27%** | **91.02%** | **2.7548** | **1.4282** |
| `gemm` | `no` | 0.8530 | N/A | N/A | 1.0000 | 0.9977 |
| `gemm` | `next_line` | 0.8550 | 0.13% | 1.21% | 1.0023 | 1.0000 |
| `gemm` | `ip_stride` | 0.8530 | 0.00% (0/1) | 0.00% | 1.0000 | 0.9977 |
| `gemm` | **`my_prefetcher`** | **1.3150** | **42.38%** | **71.80%** | **1.5416** | **1.5380** |

**Supporting Cache & Internal Prefetcher Statistics (`my_prefetcher`):**

| Workload | L1D LOAD Miss | L1D PF Access (L1D Hits) | L1D PF Useless | L2C LOAD Access (Hits / Misses) | L1D Avg. Miss Lat. | Internal Filter Drops (L1D / Inflight / L2) |
|-|-:|-:|-:|-:|-:|-:|
| `shell_sort` | 125,558 | 1,605,554 (**9**) | 200,226 | 78,784 (3,812 / 74,972) | 222.2 cyc | 4,185,223 / 777,054 / 34,171 |
| `gemm` | 76,848 | 461,551 (64,761) | **18** | 76,265 (56,225 / 20,040) | **55.15 cyc** | 421,454 / 778,157 / 93,502 |

#### 7. Local 16-Trace Performance Evaluation (`lab3-auto-run.py`)

Running the official local evaluation script (`20M warmup + 100M simulation`, 16 equally weighted traces, baseline `next_line`) yields an overall score of **`124.012251`** (equal-weight geometric mean IPC ratio **`1.240123×`** relative to `next_line`), comfortably exceeding the `>= 100` absolute-performance threshold with **zero regressions across all 16 traces** (`part3/results/local-result.json`):

| Trace | `next_line` IPC | `my_prefetcher` IPC | IPC Ratio (`custom / next_line`) |
|-|-:|-:|-:|
| `shell_sort.champsimtrace.xz` | 0.539967 | 0.771190 | **1.4282×** |
| `gemm.champsimtrace.xz` | 0.855002 | 1.314995 | **1.5380×** |
| `cache-1.champsimtrace.xz` | 1.207456 | 1.499689 | **1.2420×** |
| `cache-2.champsimtrace.xz` | 0.852244 | 1.232076 | **1.4457×** |
| `cache-3.champsimtrace.xz` | 0.250003 | 0.597945 | **2.3917×** |
| `cache-4.champsimtrace.xz` | 0.284096 | 0.289743 | **1.0199×** |
| `cache-5.champsimtrace.xz` | 1.002411 | 1.054056 | **1.0515×** |
| `cache-6.champsimtrace.xz` | 1.029560 | 1.288670 | **1.2517×** |
| `cache-7.champsimtrace.xz` | 1.101668 | 1.509409 | **1.3701×** |
| `cache-8.champsimtrace.xz` | 0.986343 | 0.999858 | **1.0137×** |
| `cache-9.champsimtrace.xz` | 0.962969 | 0.999052 | **1.0375×** |
| `cache-10.champsimtrace.xz` | 1.442330 | 1.702807 | **1.1806×** |
| `cache-11-1.champsimtrace.xz` | 1.137654 | 1.462869 | **1.2859×** |
| `cache-11-2.champsimtrace.xz` | 0.169099 | 0.187281 | **1.1075×** |
| `603.bwaves_s-1080B.champsimtrace.xz` | 1.188807 | 1.195251 | **1.0054×** |
| `654.roms_s-1021B.champsimtrace.xz` | 0.892804 | 0.905785 | **1.0145×** |
| **Geometric Mean (16 traces)** | — | — | **1.2401× (Score: 124.012251)** |

*(Additional small-scale generalization checks on unseen traces outside the 16-trace local suite—`403.gcc-48B`, `657.xz_s-56B`, and `spfa`—also yielded consistent speedups over `next_line` of +1.5%, +4.9%, and +3.3%, respectively.)*

#### 8. Discussion and Analysis

**Why `my_prefetcher` achieves large gains across diverse workloads:**
- **`shell_sort` (+175.5% vs. `no`, +42.8% vs. `next_line`):** `shell_sort` streams with varying gap sizes across passes. `next_line` only prefetches `+1` (leaving 926K demand misses and wasting 13.2M L1D hits on `MAX_TAG = 1`), while `ip_stride` breaks on zero strides. `my_prefetcher` learns both unit and multi-block timely intra-page deltas (`delta` engine issued 1.49M L1D + 142K L2C prefetches) and eliminates 4.96M redundant candidates via its exact L1D shadow and in-flight filters—resulting in only **9** L1D prefetch hits out of 1.61M issued requests. Demand misses drop by **94.5%** (`2.29M → 125.6K`), Coverage reaches **91.02%**, and Accuracy rises **12×** over `next_line` (`6.56% → 79.27%`).
- **`gemm` (+54.2% vs. `no`, +53.8% vs. `next_line`):** In Part 2, `gemm` appeared insensitive to prefetching because neither `next_line` (wrong stride) nor `ip_stride` (corrupted by same-line zero strides) could capture its non-unit strided matrix accesses, leaving 271,881 L1D misses that all hit DRAM (~169 cycles each). By ignoring same-line repeats and learning multi-block intra-page deltas with two-stage L1D/L2C lookahead, `my_prefetcher` cuts L1D demand misses by **71.7%** (`271,881 → 76,848`) and slashes L2C DRAM misses by **92.6%** (`271,879 → 20,040`), with 56,225 of the remaining 76,265 L2C loads hitting in L2C thanks to L2-only staging. Consequently, average L1D miss latency plunges from **169.1 to 55.15 cycles** and IPC jumps from `0.853` to `1.315`. Note that `gemm`'s reported L1D Accuracy (`42.38%`) understates actual usefulness because 192K of the 461K issued requests were intentional L2C-only fills (`fill_this_level = false`), which do not increment L1D's `USEFUL` counter; among L1D-filled prefetches, only **18** lines were evicted unused (`>99.99%` precision).
- **Spatial/strided, irregular, and adversarial `cache-*` + SPEC traces:** Strided/streaming workloads (`cache-1`, `cache-2`, `cache-6`, `cache-7`, `cache-10`, `cache-11-1`) gain **+18% to +45%** from deeper timely lookahead and duplicate filtering. On the irregular, pointer/graph-like workload `cache-3`, the walk-ahead `TCT` engine unlocks a **2.39×** speedup over `next_line`. On the non-repeating high-MPKI workload `cache-11-2` where `next_line` suffers 249,911 useless prefetches, confidence gating suppresses harmful prefetching and delivers **+10.8%**. On L2-resident L1D-thrashing `cache-4`, real-time accuracy throttling and the `avg_pf_lat_` L2 gate prevent pollution and yield **+2.0%**. On the two shared SPEC benchmarks (`603.bwaves_s`, `654.roms_s`), `my_prefetcher` cleanly outperforms `next_line` (`1.005×` and `1.015×`) with minimal wasted traffic.

**Access patterns that remain difficult to predict:**
- **One-time random or huge-stride ($\ge 4$ KiB) cross-page accesses under randomized physical frames (`cache-11-2`, first-pass pointer chasing):** Without virtual addresses, a first-time cross-page jump produces an unpredictable physical frame address that neither intra-page deltas nor `PTT`/`TCT` can anticipate until the transition repeats.
- **L1D-capacity/conflict-thrashing L2-resident loops (`cache-4`):** When the active working set exceeds 48 KiB L1D (but fits in 2 MiB L2C) with short reuse distance, aggressively prefetching into L1D risks evicting live lines before use; real-time throttling correctly avoids regression, leaving only modest headroom.
- **Core-bound / low-MPKI phases (`603.bwaves_s`, `654.roms_s`, `cache-8`, `cache-9`):** When L1D hit rates already exceed 99% or the ROB/branch predictor is the bottleneck, even high-accuracy prefetching yields small IPC deltas.

**Potential limitations and future improvements:**
- **Storage overhead of `TCT`/`PTT`:** To maximize coverage in ChampSim, `tct_` uses 32K entries (~768 KB in host simulation memory), which exceeds a realistic L1D hardware budget. A hardware implementation could compress tags, store irregular metadata in a reserved slice of L2C/LLC (as in Triage/MISB), or restrict `TCT` to high-MPKI PCs.
- **Per-PC timeliness tuning & virtual-address coordination:** Currently, stride ramp-up uses a shared `avg_fetch_lat_` EWMA; maintaining per-PC latency/merge-rate feedback could tailor lookahead depth independently for L2-hitting vs. DRAM-missing streams. Finally, if future platforms enable virtual-address L1D prefetching (`virtual_prefetch = true`), combining `PTT` with direct virtual-page continuation (16–32 KB logical pages) would remove cold-start misses on first-pass page crossings as well.
