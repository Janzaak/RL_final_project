#ifndef PREFETCHER_MY_PREFETCHER_H
#define PREFETCHER_MY_PREFETCHER_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "address.h"
#include "champsim.h"
#include "chrono.h"
#include "modules.h"

class my_prefetcher : public champsim::modules::prefetcher
{
public:
  using prefetcher::prefetcher;

  void prefetcher_initialize();
  uint32_t prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool useful_prefetch, access_type type,
                                    uint32_t metadata_in);
  uint32_t prefetcher_cache_fill(champsim::address addr, long set, long way, uint8_t prefetch, champsim::address evicted_addr, uint32_t metadata_in);
  void prefetcher_cycle_operate();
  void prefetcher_final_stats();

private:
  using time_point = champsim::chrono::clock::time_point;

  enum EngineId : uint8_t {
    ENG_NONE = 0,
    ENG_DELTA = 1,
    ENG_PTT = 2,
    ENG_TCT = 3,
    ENG_STREAM = 4,
    ENG_SPATIAL = 5,
    ENG_PC_TEMPORAL = 6,
    ENG_NEXT_LINE = 7,
    ENG_COUNT = 8
  };

  // --- Platform & Algorithm Constants ---
  static constexpr std::size_t BLOCKS_PER_PAGE = 64;
  static constexpr int64_t MAX_PAGE_DELTA = 63;

  // Dual-context History Tables (Enhanced Hyperion: larger capacity & deeper history)
  static constexpr std::size_t PCHT_SETS = 64;
  static constexpr std::size_t PCHT_WAYS = 4;   // 256 PCs
  static constexpr std::size_t PAGEHT_SETS = 64;
  static constexpr std::size_t PAGEHT_WAYS = 4; // 256 4KiB physical pages
  static constexpr std::size_t HIST_DEPTH = 24;

  // Dual-context Delta Tables
  static constexpr std::size_t PCDT_SETS = 64;
  static constexpr std::size_t PCDT_WAYS = 4;    // 256 PCs
  static constexpr std::size_t PAGEDT_SETS = 128;
  static constexpr std::size_t PAGEDT_WAYS = 4;  // 512 4KiB physical pages
  static constexpr std::size_t DELTAS_PER_ENTRY = 16;
  static constexpr uint8_t MAX_TOTAL_CNT = 16;
  static constexpr uint8_t MIN_TOTAL_CNT = 4;
  static constexpr std::size_t MAX_TRAIN_DELTAS = 4;
  static constexpr std::size_t MAX_ISSUE_DELTAS = 12;

  // Cross-Page Physical-Page Transition Tables (PTT)
  static constexpr std::size_t PTT_PC_SETS = 256;
  static constexpr std::size_t PTT_PC_WAYS = 4;   // 1024 (PC, Page) transitions
  static constexpr std::size_t PTT_PG_SETS = 256;
  static constexpr std::size_t PTT_PG_WAYS = 4;   // 1024 (Page, Dir) transitions
  static constexpr std::size_t PTT_CHAIN_DEPTH = 3;

  // High-Confidence Temporal Miss Correlator (TCT)
  static constexpr std::size_t TCT_SETS = 8192;
  static constexpr std::size_t TCT_WAYS = 4;      // 32768 Markov transitions
  static constexpr std::size_t TCT_MAX_WALK = 6;
  static constexpr std::size_t TCT_MAX_EMIT = 4;

  // In-Flight Tracking & Recent L2 Filter
  static constexpr std::size_t INFLIGHT_DEMAND_SETS = 16;
  static constexpr std::size_t INFLIGHT_DEMAND_WAYS = 4; // 64 entries
  static constexpr std::size_t INFLIGHT_PF_SETS = 32;
  static constexpr std::size_t INFLIGHT_PF_WAYS = 4;     // 128 entries
  static constexpr std::size_t RECENT_L2_SETS = 64;
  static constexpr std::size_t RECENT_L2_WAYS = 8;       // 512 entries

  static constexpr std::size_t STREAM_ENTRIES = 512;
  static constexpr std::size_t SPATIAL_ENTRIES = 512;
  static constexpr std::size_t POLLUTION_ENTRIES = 256;
  static constexpr uint64_t L2_SAMPLE_WINDOW = 1000;
  static constexpr uint64_t STREAM_IDLE_CYCLES = 1000;

  // Priority Prefetch Buffer (PB)
  static constexpr std::size_t PB_SIZE = 32;
  static constexpr uint64_t PB_MAX_AGE_CYCLES = 120;
  static constexpr uint64_t PB_BACKOFF_CYCLES = 3;
  static constexpr uint64_t INFLIGHT_STALE_CYCLES = 2000;
  static constexpr uint64_t RECENT_L2_DEDUP_CYCLES = 500;

  // Real-time accuracy feedback epoch
  static constexpr uint64_t ACC_EPOCH_CYCLES = 10000;

  // --- Data Structures ---

  struct ShadowLine {
    bool valid = false;
    uint64_t block_key = 0;
    bool is_prefetch = false;
    bool used = false;
    uint8_t engine = static_cast<uint8_t>(ENG_NONE);
    uint32_t fetch_latency = 0;
  };

  struct InflightDemandEntry {
    bool valid = false;
    uint64_t block_key = 0;
    uint64_t ip_key = 0;
    time_point demand_time{};
    uint64_t lru = 0;
  };

  struct InflightPfEntry {
    bool valid = false;
    uint64_t block_key = 0;
    time_point issue_time{};
    uint8_t engine = static_cast<uint8_t>(ENG_NONE);
    bool late = false;
    uint64_t lru = 0;
  };

  struct RecentL2PfEntry {
    bool valid = false;
    uint64_t block_key = 0;
    time_point issue_time{};
    bool used = false;
    uint64_t lru = 0;
  };

  struct PcHistItem {
    uint64_t block_key = 0;
    uint64_t page_key = 0;
    time_point ts{};
  };

  struct PcHistEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t lru = 0;
    std::array<PcHistItem, HIST_DEPTH> items{};
    uint8_t head = 0;
    uint8_t count = 0;

    // Fast-start intra-page stride & cross-page streak tracking
    bool has_last = false;
    uint64_t last_block_key = 0;
    uint64_t last_page_key = 0;
    int8_t last_offset = 0;
    int8_t last_stride = 0;
    uint8_t stride_conf = 0;
    uint8_t cross_page_streak = 0;
    time_point last_ts{};
    uint32_t avg_interval = 16;
  };

  struct PageHistItem {
    int8_t offset = 0;
    time_point ts{};
  };

  struct PageHistEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t lru = 0;
    std::array<PageHistItem, HIST_DEPTH> items{};
    uint8_t head = 0;
    uint8_t count = 0;

    bool has_last = false;
    int8_t last_offset = 0;
    int8_t last_stride = 0;
    uint8_t stride_conf = 0;
    time_point last_ts{};
    uint32_t avg_interval = 16;
    uint64_t first_ip = 0;
    uint64_t footprint = 0;
    int8_t first_offset = 0;
  };

  struct StreamEntry {
    uint64_t ip = 0;
    uint64_t last_block = 0;
    time_point last_time{};
    uint32_t interval = 16;
    int8_t stride = 0;
    uint8_t confidence = 0;
  };

  struct SpatialEntry {
    uint64_t ip = 0;
    int8_t offset = 0;
    uint8_t samples = 0;
    std::array<uint8_t, BLOCKS_PER_PAGE> count{};
  };

  struct TimedBlock {
    uint64_t block = 0;
    time_point time{};
    bool valid = false;
  };

  struct DeltaSlot {
    int8_t delta = 0;
    uint8_t count = 0;
  };

  struct DeltaTableEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t lru = 0;
    uint8_t total_cnt = 0;
    std::array<DeltaSlot, DELTAS_PER_ENTRY> deltas{};
  };

  struct PttEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t next_page_key = 0;
    int8_t exit_offset = 0;
    int8_t entry_offset = 0;
    uint8_t conf = 0; // 0..7
    uint64_t lru = 0;
  };

  struct TctEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t next_block_key = 0;
    uint8_t conf = 0; // 0..7
    uint64_t lru = 0;
  };

  struct PbEntry {
    bool valid = false;
    uint64_t block_key = 0;
    bool fill_l1 = false;
    float conf = 0.0f;
    uint8_t engine = static_cast<uint8_t>(ENG_NONE);
    time_point enqueue_time{};
  };

  struct Candidate {
    uint64_t block_key = 0;
    float conf = 0.0f;
    int32_t dist = 0;
    uint8_t engine = static_cast<uint8_t>(ENG_NONE);
    bool force_l2_only = false;
  };

  // --- Tables & State ---
  uint32_t num_sets_ = 64;
  uint32_t num_ways_ = 12;
  std::vector<ShadowLine> shadow_;

  std::array<std::array<InflightDemandEntry, INFLIGHT_DEMAND_WAYS>, INFLIGHT_DEMAND_SETS> inflight_demand_{};
  std::array<std::array<InflightPfEntry, INFLIGHT_PF_WAYS>, INFLIGHT_PF_SETS> inflight_pf_{};
  std::array<std::array<RecentL2PfEntry, RECENT_L2_WAYS>, RECENT_L2_SETS> recent_l2_pf_{};

  std::array<std::array<PcHistEntry, PCHT_WAYS>, PCHT_SETS> pcht_{};
  std::array<std::array<PageHistEntry, PAGEHT_WAYS>, PAGEHT_SETS> pageht_{};
  std::array<std::array<DeltaTableEntry, PCDT_WAYS>, PCDT_SETS> pcdt_{};
  std::array<std::array<DeltaTableEntry, PAGEDT_WAYS>, PAGEDT_SETS> pagedt_{};

  std::array<std::array<PttEntry, PTT_PC_WAYS>, PTT_PC_SETS> ptt_pc_{};
  std::array<std::array<PttEntry, PTT_PG_WAYS>, PTT_PG_SETS> ptt_pg_{};
  std::array<std::array<TctEntry, TCT_WAYS>, 2 * TCT_SETS> tct_{};

  std::array<StreamEntry, STREAM_ENTRIES> streams_{};
  std::array<SpatialEntry, SPATIAL_ENTRIES> spatial_{};
  std::array<TimedBlock, POLLUTION_ENTRIES> pollution_{};
  std::array<TimedBlock, STREAM_ENTRIES> adjacent_probes_{};
  std::array<PbEntry, PB_SIZE> pb_{};
  std::size_t pb_count_ = 0;
  time_point pb_backoff_until_{};
  bool pb_backoff_active_ = false;

  uint64_t lru_clock_ = 1;
  bool has_last_irreg_miss_ = false;
  uint64_t last_irreg_miss_block_ = 0;
  uint64_t last_irreg_miss_page_ = 0;

  // Latency EWMA: overall, demand-only, and prefetch-fill-only (breaks L2 feedback loop)
  uint32_t avg_fetch_lat_ = 64;
  uint32_t avg_demand_lat_ = 64;
  uint32_t avg_pf_lat_ = 64;

  // Real-time accuracy feedback
  time_point last_epoch_time_{};
  bool epoch_initialized_ = false;

  uint64_t l1_useful_epoch_ = 0;
  uint64_t l1_useless_epoch_ = 0;
  uint64_t l2_useful_epoch_ = 0;
  uint64_t l2_useless_epoch_ = 0;
  uint64_t l1_pollution_epoch_ = 0;
  bool l1_polluted_ = false;
  uint64_t loads_epoch_ = 0;
  uint64_t misses_epoch_ = 0;
  uint64_t custom_useful_epoch_ = 0;
  uint64_t adjacent_matches_ = 0;
  bool next_line_mode_ = false;
  time_point last_slow_fill_ = time_point::min();
  float rt_l1_acc_ = 0.85f;
  float rt_l2_acc_ = 0.50f;

  std::array<uint64_t, ENG_COUNT> eng_useful_epoch_{};
  std::array<uint64_t, ENG_COUNT> eng_useless_epoch_{};
  std::array<float, ENG_COUNT> rt_eng_acc_{1.0f, 0.85f, 0.75f, 0.75f, 0.85f, 0.75f, 0.75f, 0.75f};

  // Cumulative stats
  std::array<uint64_t, ENG_COUNT> stat_issued_l1_{};
  std::array<uint64_t, ENG_COUNT> stat_issued_l2_{};
  uint64_t stat_timely_ = 0;
  uint64_t stat_late_ = 0;
  uint64_t stat_unused_ = 0;
  uint64_t stat_pollution_ = 0;
  uint64_t stat_filtered_l1_ = 0;
  uint64_t stat_filtered_inflight_ = 0;
  uint64_t stat_filtered_l2_ = 0;

  // --- Helper Methods ---
  static uint64_t mix64(uint64_t x);
  uint64_t elapsed_cycles(time_point start, time_point end) const;
  void ensure_initialized();
  void maybe_update_epoch(time_point now);

  // L1D Shadow helpers
  bool is_in_l1d(uint64_t block_key) const;
  ShadowLine* find_in_l1d(uint64_t block_key);

  // In-flight & L2 filter helpers
  InflightDemandEntry* find_inflight_demand(uint64_t block_key, time_point now);
  bool record_inflight_demand(uint64_t block_key, uint64_t ip_key, time_point now);

  InflightPfEntry* find_inflight_pf(uint64_t block_key, time_point now);
  void record_inflight_pf(uint64_t block_key, time_point now, uint8_t engine);

  RecentL2PfEntry* find_recent_l2_pf(uint64_t block_key, time_point now);
  void retire_l2_sample(RecentL2PfEntry& entry);
  void record_recent_l2_pf(uint64_t block_key, time_point now);

  // History & Delta Table helpers
  PcHistEntry* lookup_pcht(uint64_t ip_key, bool allocate);
  PageHistEntry* lookup_pageht(uint64_t page_key, bool allocate);
  DeltaTableEntry* lookup_pcdt(uint64_t ip_key, bool allocate);
  DeltaTableEntry* lookup_pagedt(uint64_t page_key, bool allocate);

  void record_history_and_ptt(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, time_point now);
  void update_delta_table(DeltaTableEntry* entry, const std::array<int8_t, MAX_TRAIN_DELTAS>& deltas, std::size_t num_deltas);
  void train_timely_deltas(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, time_point demand_time, uint64_t lat_cycles);

  // PTT helpers
  void update_ptt_pc(uint64_t ip_key, uint64_t prev_page, int8_t exit_offset, uint64_t next_page, int8_t entry_offset);
  void update_ptt_pg(uint64_t prev_page, uint8_t dir, uint64_t next_page, int8_t entry_offset);
  const PttEntry* lookup_ptt_pc(uint64_t ip_key, uint64_t page_key) const;
  const PttEntry* lookup_ptt_dir(uint64_t ip_key, uint64_t page_key, uint8_t dir) const;

  // TCT helpers
  void update_tct(uint64_t prev_block, uint64_t curr_block, uint64_t ip = 0);
  const TctEntry* lookup_tct(uint64_t block_key, uint64_t ip = 0) const;

  // Stream continuation, page footprint transfer, and issuing
  void continue_stream(uint64_t block_key, uint64_t ip_key, bool ordinary_hit, time_point now);
  SpatialEntry& spatial_entry(uint64_t ip, int8_t offset);
  void train_spatial(const PageHistEntry& page);
  void predict_spatial(const PageHistEntry& page, uint64_t page_key, std::vector<Candidate>& candidates);
  bool has_queue_room(bool fill_l1) const;
  bool allow_l2(time_point now) const;
  void generate_and_issue(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, bool is_demand_miss, uint8_t hit_engine, time_point now);
  void submit_candidate(uint64_t pf_block_key, float conf, uint8_t engine, bool force_l2_only, time_point now);
  bool try_issue_prefetch(uint64_t pf_block_key, bool fill_l1, uint8_t engine, time_point now);
  void enqueue_pb(uint64_t pf_block_key, bool fill_l1, float conf, uint8_t engine, time_point now);
  void drain_pb(time_point now, std::size_t max_issue);
};

#endif
