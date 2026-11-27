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
