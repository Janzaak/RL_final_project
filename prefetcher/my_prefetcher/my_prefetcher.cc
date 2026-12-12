#include "my_prefetcher.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fmt/core.h>

#include "cache.h"

uint64_t my_prefetcher::mix64(uint64_t x)
{
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return x;
}

uint64_t my_prefetcher::elapsed_cycles(time_point start, time_point end) const
{
  if (end <= start) {
    return 0;
  }
  const auto diff = (end - start) / intern_->clock_period;
  return diff > 0 ? static_cast<uint64_t>(diff) : 0ULL;
}

void my_prefetcher::ensure_initialized()
{
  if (!shadow_.empty()) {
    return;
  }
  if (intern_ != nullptr) {
    num_sets_ = intern_->NUM_SET;
    num_ways_ = intern_->NUM_WAY;
  }
  shadow_.assign(static_cast<std::size_t>(num_sets_) * static_cast<std::size_t>(num_ways_), ShadowLine{});
}

void my_prefetcher::prefetcher_initialize()
{
  ensure_initialized();
}

void my_prefetcher::maybe_update_epoch(time_point now)
{
  if (!epoch_initialized_) {
    last_epoch_time_ = now;
    epoch_initialized_ = true;
    return;
  }
  if (elapsed_cycles(last_epoch_time_, now) < ACC_EPOCH_CYCLES) {
    return;
  }
  last_epoch_time_ = now;

  const uint64_t l1_tot = l1_useful_epoch_ + l1_useless_epoch_;
  if (l1_tot >= 16) {
    rt_l1_acc_ = static_cast<float>(l1_useful_epoch_) / static_cast<float>(l1_tot);
  } else {
    rt_l1_acc_ = 0.8f * rt_l1_acc_ + 0.2f * 0.82f;
  }
  l1_useful_epoch_ >>= 1;
  l1_useless_epoch_ >>= 1;

  const uint64_t l2_tot = l2_useful_epoch_ + l2_useless_epoch_;
  if (l2_tot >= 16) {
    rt_l2_acc_ = static_cast<float>(l2_useful_epoch_) / static_cast<float>(l2_tot);
  } else {
    rt_l2_acc_ = 0.8f * rt_l2_acc_ + 0.2f * 0.50f;
  }
  l2_useful_epoch_ >>= 1;
  l2_useless_epoch_ >>= 1;

  for (std::size_t e = 1; e < ENG_COUNT; ++e) {
    const uint64_t etot = eng_useful_epoch_[e] + eng_useless_epoch_[e];
    if (etot >= 16) {
      rt_eng_acc_[e] = static_cast<float>(eng_useful_epoch_[e]) / static_cast<float>(etot);
    } else {
      rt_eng_acc_[e] = 0.85f * rt_eng_acc_[e] + 0.15f * 0.72f;
    }
    eng_useful_epoch_[e] >>= 1;
    eng_useless_epoch_[e] >>= 1;
  }
}

bool my_prefetcher::is_in_l1d(uint64_t block_key) const
{
  const std::size_t set_idx = static_cast<std::size_t>(block_key % static_cast<uint64_t>(num_sets_));
  const std::size_t base = set_idx * static_cast<std::size_t>(num_ways_);
  for (std::size_t w = 0; w < static_cast<std::size_t>(num_ways_); ++w) {
    const auto& line = shadow_[base + w];
    if (line.valid && line.block_key == block_key) {
      return true;
    }
  }
  return false;
}

my_prefetcher::ShadowLine* my_prefetcher::find_in_l1d(uint64_t block_key)
{
  const std::size_t set_idx = static_cast<std::size_t>(block_key % static_cast<uint64_t>(num_sets_));
  const std::size_t base = set_idx * static_cast<std::size_t>(num_ways_);
  for (std::size_t w = 0; w < static_cast<std::size_t>(num_ways_); ++w) {
    auto& line = shadow_[base + w];
    if (line.valid && line.block_key == block_key) {
      return &line;
    }
  }
  return nullptr;
}

my_prefetcher::InflightDemandEntry* my_prefetcher::find_inflight_demand(uint64_t block_key, time_point now)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (INFLIGHT_DEMAND_SETS - 1));
  for (auto& e : inflight_demand_[set_idx]) {
    if (e.valid && e.block_key == block_key) {
      if (elapsed_cycles(e.demand_time, now) > INFLIGHT_STALE_CYCLES) {
        e.valid = false;
        return nullptr;
      }
      return &e;
    }
  }
  return nullptr;
}

void my_prefetcher::record_inflight_demand(uint64_t block_key, uint64_t ip_key, time_point now)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (INFLIGHT_DEMAND_SETS - 1));
  auto& set = inflight_demand_[set_idx];
  InflightDemandEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.block_key == block_key) {
      if (elapsed_cycles(e.demand_time, now) > INFLIGHT_STALE_CYCLES) {
        e.demand_time = now;
        e.ip_key = ip_key;
      }
      e.lru = ++lru_clock_;
      return;
    }
    if (!e.valid) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  victim->valid = true;
  victim->block_key = block_key;
  victim->ip_key = ip_key;
  victim->demand_time = now;
  victim->lru = ++lru_clock_;
}

my_prefetcher::InflightPfEntry* my_prefetcher::find_inflight_pf(uint64_t block_key, time_point now)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (INFLIGHT_PF_SETS - 1));
  for (auto& e : inflight_pf_[set_idx]) {
    if (e.valid && e.block_key == block_key) {
      if (elapsed_cycles(e.issue_time, now) > INFLIGHT_STALE_CYCLES) {
        e.valid = false;
        return nullptr;
      }
      return &e;
    }
  }
  return nullptr;
}

void my_prefetcher::record_inflight_pf(uint64_t block_key, time_point now, uint8_t engine)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (INFLIGHT_PF_SETS - 1));
  auto& set = inflight_pf_[set_idx];
  InflightPfEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.block_key == block_key) {
      e.issue_time = now;
      e.engine = engine;
      e.merged_useful = false;
      e.lru = ++lru_clock_;
      return;
    }
    if (!e.valid || elapsed_cycles(e.issue_time, now) > INFLIGHT_STALE_CYCLES) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  victim->valid = true;
  victim->block_key = block_key;
  victim->issue_time = now;
  victim->engine = engine;
  victim->merged_useful = false;
  victim->lru = ++lru_clock_;
}

my_prefetcher::RecentL2PfEntry* my_prefetcher::find_recent_l2_pf(uint64_t block_key)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (RECENT_L2_SETS - 1));
  for (auto& e : recent_l2_pf_[set_idx]) {
    if (e.valid && e.block_key == block_key) {
      return &e;
    }
  }
  return nullptr;
}

void my_prefetcher::record_recent_l2_pf(uint64_t block_key, time_point now, uint8_t engine)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (RECENT_L2_SETS - 1));
  auto& set = recent_l2_pf_[set_idx];
  RecentL2PfEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.block_key == block_key) {
      e.issue_time = now;
      e.engine = engine;
      e.used = false;
      e.lru = ++lru_clock_;
      return;
    }
    if (!e.valid) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  if (victim->valid && !victim->used) {
    ++l2_useless_epoch_;
    if (victim->engine < ENG_COUNT) {
      ++eng_useless_epoch_[victim->engine];
    }
  }
  victim->valid = true;
  victim->block_key = block_key;
  victim->issue_time = now;
  victim->engine = engine;
  victim->used = false;
  victim->lru = ++lru_clock_;
}

my_prefetcher::PcHistEntry* my_prefetcher::lookup_pcht(uint64_t ip_key, bool allocate)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(ip_key) & (PCHT_SETS - 1));
  auto& set = pcht_[set_idx];
  PcHistEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == ip_key) {
      e.lru = ++lru_clock_;
      return &e;
    }
    if (!e.valid) {
      victim = &e;
      if (allocate) {
        break;
      }
    } else if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  if (!allocate) {
    return nullptr;
  }
  *victim = PcHistEntry{};
  victim->valid = true;
  victim->tag = ip_key;
  victim->lru = ++lru_clock_;
  return victim;
}

my_prefetcher::PageHistEntry* my_prefetcher::lookup_pageht(uint64_t page_key, bool allocate)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(page_key) & (PAGEHT_SETS - 1));
  auto& set = pageht_[set_idx];
  PageHistEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == page_key) {
      e.lru = ++lru_clock_;
      return &e;
    }
    if (!e.valid) {
      victim = &e;
      if (allocate) {
        break;
      }
    } else if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  if (!allocate) {
    return nullptr;
  }
  *victim = PageHistEntry{};
  victim->valid = true;
  victim->tag = page_key;
  victim->lru = ++lru_clock_;
  return victim;
}

my_prefetcher::DeltaTableEntry* my_prefetcher::lookup_pcdt(uint64_t ip_key, bool allocate)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(ip_key) & (PCDT_SETS - 1));
  auto& set = pcdt_[set_idx];
  DeltaTableEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == ip_key) {
      e.lru = ++lru_clock_;
      return &e;
    }
    if (!e.valid) {
      victim = &e;
      if (allocate) {
        break;
      }
    } else if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  if (!allocate) {
    return nullptr;
  }
  *victim = DeltaTableEntry{};
  victim->valid = true;
  victim->tag = ip_key;
  victim->lru = ++lru_clock_;
  return victim;
}

my_prefetcher::DeltaTableEntry* my_prefetcher::lookup_pagedt(uint64_t page_key, bool allocate)
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(page_key) & (PAGEDT_SETS - 1));
  auto& set = pagedt_[set_idx];
  DeltaTableEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == page_key) {
      e.lru = ++lru_clock_;
      return &e;
    }
    if (!e.valid) {
      victim = &e;
      if (allocate) {
        break;
      }
    } else if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  if (!allocate) {
    return nullptr;
  }
  *victim = DeltaTableEntry{};
  victim->valid = true;
  victim->tag = page_key;
  victim->lru = ++lru_clock_;
  return victim;
}

void my_prefetcher::update_ptt_pc(uint64_t ip_key, uint64_t prev_page, int8_t exit_offset, uint64_t next_page, int8_t entry_offset)
{
  const uint64_t key = mix64(ip_key ^ (prev_page * 0x9e3779b97f4a7c15ULL));
  const std::size_t set_idx = static_cast<std::size_t>(key & (PTT_PC_SETS - 1));
  auto& set = ptt_pc_[set_idx];
  PttEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == key) {
      e.lru = ++lru_clock_;
      if (e.next_page_key == next_page) {
        if (e.conf < 7) {
          ++e.conf;
        }
        e.exit_offset = exit_offset;
        e.entry_offset = entry_offset;
      } else {
        if (e.conf <= 1) {
          e.next_page_key = next_page;
          e.exit_offset = exit_offset;
          e.entry_offset = entry_offset;
          e.conf = 1;
        } else {
          --e.conf;
        }
      }
      return;
    }
    if (!e.valid) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  victim->valid = true;
  victim->tag = key;
  victim->next_page_key = next_page;
  victim->exit_offset = exit_offset;
  victim->entry_offset = entry_offset;
  victim->conf = 1;
  victim->lru = ++lru_clock_;
}

void my_prefetcher::update_ptt_pg(uint64_t prev_page, uint8_t dir, uint64_t next_page, int8_t entry_offset)
{
  const uint64_t tag = (prev_page << 1) | static_cast<uint64_t>(dir & 1U);
  const std::size_t set_idx = static_cast<std::size_t>(mix64(tag) & (PTT_PG_SETS - 1));
  auto& set = ptt_pg_[set_idx];
  PttEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == tag) {
      e.lru = ++lru_clock_;
      if (e.next_page_key == next_page) {
        if (e.conf < 7) {
          ++e.conf;
        }
        e.entry_offset = entry_offset;
      } else {
        if (e.conf <= 1) {
          e.next_page_key = next_page;
          e.entry_offset = entry_offset;
          e.conf = 1;
        } else {
          --e.conf;
        }
      }
      return;
    }
    if (!e.valid) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  victim->valid = true;
  victim->tag = tag;
  victim->next_page_key = next_page;
  victim->exit_offset = (dir == 0U) ? 63 : 0;
  victim->entry_offset = entry_offset;
  victim->conf = 1;
  victim->lru = ++lru_clock_;
}

const my_prefetcher::PttEntry* my_prefetcher::lookup_ptt_pc(uint64_t ip_key, uint64_t page_key) const
{
  if (ip_key == 0) {
    return nullptr;
  }
  const uint64_t key = mix64(ip_key ^ (page_key * 0x9e3779b97f4a7c15ULL));
  const std::size_t set_idx = static_cast<std::size_t>(key & (PTT_PC_SETS - 1));
  for (const auto& e : ptt_pc_[set_idx]) {
    if (e.valid && e.tag == key && e.conf >= 2) {
      return &e;
    }
  }
  return nullptr;
}

const my_prefetcher::PttEntry* my_prefetcher::lookup_ptt_dir(uint64_t ip_key, uint64_t page_key, uint8_t dir) const
{
  const PttEntry* best = lookup_ptt_pc(ip_key, page_key);
  const uint64_t tag = (page_key << 1) | static_cast<uint64_t>(dir & 1U);
  const std::size_t set_idx = static_cast<std::size_t>(mix64(tag) & (PTT_PG_SETS - 1));
  for (const auto& e : ptt_pg_[set_idx]) {
    if (e.valid && e.tag == tag && e.conf >= 2) {
      if (best == nullptr || e.conf > best->conf) {
        best = &e;
      }
      break;
    }
  }
  return best;
}

void my_prefetcher::update_tct(uint64_t prev_block, uint64_t curr_block)
{
  if (prev_block == curr_block) {
    return;
  }
  const std::size_t set_idx = static_cast<std::size_t>(mix64(prev_block) & (TCT_SETS - 1));
  auto& set = tct_[set_idx];
  TctEntry* victim = &set[0];
  for (auto& e : set) {
    if (e.valid && e.tag == prev_block) {
      e.lru = ++lru_clock_;
      if (e.next_block_key == curr_block) {
        if (e.conf < 7) {
          ++e.conf;
        }
      } else {
        if (e.conf <= 1) {
          e.next_block_key = curr_block;
          e.conf = 1;
        } else {
          --e.conf;
        }
      }
      return;
    }
    if (!e.valid) {
      victim = &e;
      break;
    }
    if (e.lru < victim->lru) {
      victim = &e;
    }
  }
  victim->valid = true;
  victim->tag = prev_block;
  victim->next_block_key = curr_block;
  victim->conf = 1;
  victim->lru = ++lru_clock_;
}

const my_prefetcher::TctEntry* my_prefetcher::lookup_tct(uint64_t block_key) const
{
  const std::size_t set_idx = static_cast<std::size_t>(mix64(block_key) & (TCT_SETS - 1));
  for (const auto& e : tct_[set_idx]) {
    if (e.valid && e.tag == block_key && e.conf >= 2) {
      return &e;
    }
  }
  return nullptr;
}

void my_prefetcher::record_history_and_ptt(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, time_point now)
{
  // 1. Update PC History Table & PTT
  if (ip_key != 0) {
    auto* pche = lookup_pcht(ip_key, true);
    if (!pche->has_last || pche->last_block_key != block_key) {
      if (pche->has_last) {
        const uint64_t iv = std::clamp<uint64_t>(elapsed_cycles(pche->last_ts, now), 1ULL, 512ULL);
        pche->avg_interval = static_cast<uint32_t>((3ULL * pche->avg_interval + iv) / 4ULL);

        if (pche->last_page_key == page_key) {
          pche->cross_page_streak = 0;
          const int64_t diff = static_cast<int64_t>(offset) - static_cast<int64_t>(pche->last_offset);
          if (diff != 0 && diff >= -MAX_PAGE_DELTA && diff <= MAX_PAGE_DELTA) {
            const int8_t s = static_cast<int8_t>(diff);
            if (s == pche->last_stride) {
              if (pche->stride_conf < 7) {
                ++pche->stride_conf;
              }
            } else {
              pche->last_stride = s;
              pche->stride_conf = 1;
            }
          }
        } else {
          if (pche->cross_page_streak < 7) {
            ++pche->cross_page_streak;
          }
          update_ptt_pc(ip_key, pche->last_page_key, pche->last_offset, page_key, offset);
          if (pche->last_offset >= 48 && offset <= 15) {
            update_ptt_pg(pche->last_page_key, 0, page_key, offset);
          } else if (pche->last_offset <= 15 && offset >= 48) {
            update_ptt_pg(pche->last_page_key, 1, page_key, offset);
          }
          // Keep stride_conf intact on normal sequential page wrap; decay on irregular jump
          const bool clean_wrap = (pche->last_stride > 0 && pche->last_offset >= 48 && offset <= 15) ||
                                  (pche->last_stride < 0 && pche->last_offset <= 15 && offset >= 48);
          if (!clean_wrap && pche->stride_conf > 1) {
            --pche->stride_conf;
          }
        }
      }

      pche->items[pche->head] = PcHistItem{block_key, page_key, now};
      pche->head = static_cast<uint8_t>((pche->head + 1) % HIST_DEPTH);
      if (pche->count < HIST_DEPTH) {
        ++pche->count;
      }

      pche->has_last = true;
      pche->last_block_key = block_key;
      pche->last_page_key = page_key;
      pche->last_offset = offset;
      pche->last_ts = now;
    }
  }

  // 2. Update Page History Table
  auto* pge = lookup_pageht(page_key, true);
  if (!pge->has_last || pge->last_offset != offset) {
    if (pge->has_last) {
      const uint64_t iv = std::clamp<uint64_t>(elapsed_cycles(pge->last_ts, now), 1ULL, 512ULL);
      pge->avg_interval = static_cast<uint32_t>((3ULL * pge->avg_interval + iv) / 4ULL);

      const int64_t diff = static_cast<int64_t>(offset) - static_cast<int64_t>(pge->last_offset);
      if (diff != 0 && diff >= -MAX_PAGE_DELTA && diff <= MAX_PAGE_DELTA) {
        const int8_t s = static_cast<int8_t>(diff);
        if (s == pge->last_stride) {
          if (pge->stride_conf < 7) {
            ++pge->stride_conf;
          }
        } else {
          pge->last_stride = s;
          pge->stride_conf = 1;
        }
      }
    }

    pge->items[pge->head] = PageHistItem{offset, now};
    pge->head = static_cast<uint8_t>((pge->head + 1) % HIST_DEPTH);
    if (pge->count < HIST_DEPTH) {
      ++pge->count;
    }

    pge->has_last = true;
    pge->last_offset = offset;
    pge->last_ts = now;
  }
}

void my_prefetcher::update_delta_table(DeltaTableEntry* entry, const std::array<int8_t, MAX_TRAIN_DELTAS>& deltas, std::size_t num_deltas)
{
  if (entry == nullptr || num_deltas == 0) {
    return;
  }
  if (entry->total_cnt >= MAX_TOTAL_CNT) {
    entry->total_cnt = static_cast<uint8_t>(entry->total_cnt >> 1);
    for (auto& slot : entry->deltas) {
      slot.count = static_cast<uint8_t>(slot.count >> 1);
      if (slot.count == 0) {
        slot.delta = 0;
      }
    }
  }
  ++entry->total_cnt;

  for (std::size_t i = 0; i < num_deltas; ++i) {
    const int8_t d = deltas[i];
    if (d == 0) {
      continue;
    }
    DeltaSlot* found = nullptr;
    DeltaSlot* lowest = &entry->deltas[0];
    for (auto& slot : entry->deltas) {
      if (slot.count > 0 && slot.delta == d) {
        found = &slot;
        break;
      }
      if (slot.count == 0) {
        if (lowest->count > 0) {
          lowest = &slot;
        }
      } else if (slot.count < lowest->count) {
        lowest = &slot;
      }
    }
    if (found != nullptr) {
      if (found->count < entry->total_cnt) {
        ++found->count;
      }
    } else {
      lowest->delta = d;
      lowest->count = 1;
    }
  }
}

void my_prefetcher::train_timely_deltas(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, time_point demand_time, uint64_t lat_cycles)
{
  const uint64_t clamped_lat = std::clamp<uint64_t>(lat_cycles, 1ULL, 2000ULL);
  if (lat_cycles > 0 && lat_cycles <= 1000) {
    avg_fetch_lat_ = static_cast<uint32_t>((7ULL * avg_fetch_lat_ + lat_cycles) / 8ULL);
  }

  // --- 1. Train PC Delta Table ---
  if (ip_key != 0) {
    auto* pche = lookup_pcht(ip_key, false);
    if (pche != nullptr && pche->count > 0) {
      std::array<int8_t, MAX_TRAIN_DELTAS> timely{};
      std::size_t n_timely = 0;
      std::array<int8_t, MAX_TRAIN_DELTAS> fallback{};
      std::size_t n_fallback = 0;

      for (std::size_t k = 0; k < pche->count; ++k) {
        const std::size_t idx = (static_cast<std::size_t>(pche->head) + HIST_DEPTH - 1 - k) % HIST_DEPTH;
        const auto& h = pche->items[idx];
        if (h.ts >= demand_time || h.page_key != page_key) {
          continue;
        }
        const int64_t diff = static_cast<int64_t>(block_key) - static_cast<int64_t>(h.block_key);
        if (diff == 0 || diff < -MAX_PAGE_DELTA || diff > MAX_PAGE_DELTA) {
          continue;
        }
        const int8_t d = static_cast<int8_t>(diff);
        const uint64_t gap = elapsed_cycles(h.ts, demand_time);

        if (gap >= clamped_lat) {
          bool dup = false;
          for (std::size_t j = 0; j < n_timely; ++j) {
            if (timely[j] == d) {
              dup = true;
              break;
            }
          }
          if (!dup && n_timely < MAX_TRAIN_DELTAS) {
            timely[n_timely++] = d;
          }
          if (n_timely >= MAX_TRAIN_DELTAS) {
            break;
          }
        } else {
          if (n_fallback < 2) {
            bool dup = false;
            for (std::size_t j = 0; j < n_fallback; ++j) {
              if (fallback[j] == d) {
                dup = true;
                break;
              }
            }
            if (!dup) {
              fallback[n_fallback++] = d;
            }
          } else if (fallback[1] != d && fallback[0] != d) {
            fallback[0] = fallback[1];
            fallback[1] = d;
          }
        }
      }

      if (n_timely > 0) {
        update_delta_table(lookup_pcdt(ip_key, true), timely, n_timely);
      } else if (n_fallback > 0) {
        update_delta_table(lookup_pcdt(ip_key, true), fallback, n_fallback);
      }
    }
  }

  // --- 2. Train Page Delta Table ---
  auto* pge = lookup_pageht(page_key, false);
  if (pge != nullptr && pge->count > 0) {
    std::array<int8_t, MAX_TRAIN_DELTAS> timely{};
    std::size_t n_timely = 0;
    std::array<int8_t, MAX_TRAIN_DELTAS> fallback{};
    std::size_t n_fallback = 0;

    for (std::size_t k = 0; k < pge->count; ++k) {
      const std::size_t idx = (static_cast<std::size_t>(pge->head) + HIST_DEPTH - 1 - k) % HIST_DEPTH;
      const auto& h = pge->items[idx];
      if (h.ts >= demand_time) {
        continue;
      }
      const int64_t diff = static_cast<int64_t>(offset) - static_cast<int64_t>(h.offset);
      if (diff == 0 || diff < -MAX_PAGE_DELTA || diff > MAX_PAGE_DELTA) {
        continue;
      }
      const int8_t d = static_cast<int8_t>(diff);
      const uint64_t gap = elapsed_cycles(h.ts, demand_time);

      if (gap >= clamped_lat) {
        bool dup = false;
        for (std::size_t j = 0; j < n_timely; ++j) {
          if (timely[j] == d) {
            dup = true;
            break;
          }
        }
        if (!dup && n_timely < MAX_TRAIN_DELTAS) {
          timely[n_timely++] = d;
        }
        if (n_timely >= MAX_TRAIN_DELTAS) {
          break;
        }
      } else {
        if (n_fallback < 2) {
          bool dup = false;
          for (std::size_t j = 0; j < n_fallback; ++j) {
            if (fallback[j] == d) {
              dup = true;
              break;
            }
          }
          if (!dup) {
            fallback[n_fallback++] = d;
          }
        } else if (fallback[1] != d && fallback[0] != d) {
          fallback[0] = fallback[1];
          fallback[1] = d;
        }
      }
    }

    if (n_timely > 0) {
      update_delta_table(lookup_pagedt(page_key, true), timely, n_timely);
    } else if (n_fallback > 0) {
      update_delta_table(lookup_pagedt(page_key, true), fallback, n_fallback);
    }
  }
}

void my_prefetcher::generate_and_issue(uint64_t block_key, uint64_t page_key, int8_t offset, uint64_t ip_key, bool is_demand_miss, uint8_t hit_engine,
                                       time_point now)
{
  std::array<float, 128> delta_conf{};
  std::array<bool, 128> delta_far_l2{};
  std::array<bool, 128> from_pc{};

  // 1. Query PC Delta Table
  if (ip_key != 0) {
    const auto* pcd = lookup_pcdt(ip_key, false);
    if (pcd != nullptr && pcd->total_cnt >= MIN_TOTAL_CNT) {
      const float denom = static_cast<float>(pcd->total_cnt);
      for (const auto& slot : pcd->deltas) {
        if (slot.count > 0 && slot.delta != 0) {
          const std::size_t idx = static_cast<std::size_t>(static_cast<int>(slot.delta) + 64);
          const float c = static_cast<float>(slot.count) / denom;
          if (c > delta_conf[idx]) {
            delta_conf[idx] = c;
          }
          from_pc[idx] = true;
        }
      }
    }
  }

  // 2. Query Page Delta Table
  const auto* pgd = lookup_pagedt(page_key, false);
  if (pgd != nullptr && pgd->total_cnt >= MIN_TOTAL_CNT) {
    const float denom = static_cast<float>(pgd->total_cnt);
    for (const auto& slot : pgd->deltas) {
      if (slot.count > 0 && slot.delta != 0) {
        const std::size_t idx = static_cast<std::size_t>(static_cast<int>(slot.delta) + 64);
        const float c = static_cast<float>(slot.count) / denom;
        if (from_pc[idx]) {
          delta_conf[idx] = std::min(1.0f, std::max(delta_conf[idx], c) + 0.10f);
        } else if (c > delta_conf[idx]) {
          delta_conf[idx] = c;
        }
      }
    }
  }

  // 3. Coordinated Two-Stage Stream / Stride Ramp-Up
  const bool dram_bound = (avg_pf_lat_ >= 24U || avg_demand_lat_ >= 24U || avg_fetch_lat_ >= 24U);
  auto add_stride_ramp = [&](int8_t stride, uint8_t sconf, uint32_t avg_iv) {
    if (stride == 0 || sconf < 2) {
      return;
    }
    const uint32_t eff_iv = std::max<uint32_t>(avg_iv, 4U);
    const uint32_t target_deg = std::clamp<uint32_t>((avg_fetch_lat_ + eff_iv - 1U) / eff_iv + 1U, 2U, 12U);
    const uint32_t max_near = (sconf >= 4 && rt_l1_acc_ >= 0.80f) ? 8U : ((sconf >= 3) ? 6U : 3U);
    const uint32_t near_deg = std::min<uint32_t>(target_deg, max_near);
    const uint32_t total_deg = (dram_bound && sconf >= 4) ? std::max<uint32_t>(near_deg, std::min<uint32_t>(target_deg, 12U)) : near_deg;

    const float base_c = (sconf >= 4) ? 0.90f : (sconf == 3 ? 0.75f : 0.48f);
    for (uint32_t step = 1; step <= total_deg; ++step) {
      const int64_t d = static_cast<int64_t>(stride) * static_cast<int64_t>(step);
      if (d < -MAX_PAGE_DELTA || d > MAX_PAGE_DELTA) {
        break;
      }
      const std::size_t idx = static_cast<std::size_t>(static_cast<int>(d) + 64);
      const float c = std::max(0.28f, base_c - 0.02f * static_cast<float>(step - 1U));
      if (c > delta_conf[idx]) {
        delta_conf[idx] = c;
        delta_far_l2[idx] = (step > near_deg);
      } else if (step <= near_deg) {
        delta_far_l2[idx] = false;
      }
    }
  };

  const PcHistEntry* pche = (ip_key != 0) ? lookup_pcht(ip_key, false) : nullptr;
  if (pche != nullptr) {
    add_stride_ramp(pche->last_stride, pche->stride_conf, pche->avg_interval);
  }
  if (const auto* pge = lookup_pageht(page_key, false); pge != nullptr) {
    add_stride_ramp(pge->last_stride, pge->stride_conf, pge->avg_interval);
  }

  // 4. Materialize spatial & overflow-PTT candidates
  std::vector<Candidate> cands;
  cands.reserve(28);
  std::size_t high_conf_spatial = 0;

  for (int d = -static_cast<int>(MAX_PAGE_DELTA); d <= static_cast<int>(MAX_PAGE_DELTA); ++d) {
    if (d == 0) {
      continue;
    }
    const std::size_t idx = static_cast<std::size_t>(d + 64);
    const float c = delta_conf[idx];
    if (c < 0.22f) {
      continue;
    }
    const int target_off = static_cast<int>(offset) + d;
    if (target_off >= 0 && target_off < static_cast<int>(BLOCKS_PER_PAGE)) {
      const uint64_t pf_blk = static_cast<uint64_t>(static_cast<int64_t>(block_key) + static_cast<int64_t>(d));
      cands.push_back(Candidate{pf_blk, c, std::abs(d), static_cast<uint8_t>(ENG_DELTA), delta_far_l2[idx]});
      if (c >= 0.55f) {
        ++high_conf_spatial;
      }
    } else if (c >= 0.45f) {
      // Crosses 4KiB physical page boundary: translate via high-confidence PTT
      const uint8_t dir = (target_off >= static_cast<int>(BLOCKS_PER_PAGE)) ? 0U : 1U;
      if (const auto* ptt = lookup_ptt_dir(ip_key, page_key, dir); ptt != nullptr) {
        const int overflow = (dir == 0U) ? (target_off - static_cast<int>(BLOCKS_PER_PAGE)) : (target_off + 1);
        const int next_off = static_cast<int>(ptt->entry_offset) + overflow;
        if (next_off >= 0 && next_off < static_cast<int>(BLOCKS_PER_PAGE)) {
          const uint64_t pf_blk = (ptt->next_page_key << 6) | static_cast<uint64_t>(next_off);
          const float ptt_scale = (ptt->conf >= 3) ? 0.92f : 0.68f;
          cands.push_back(Candidate{pf_blk, c * ptt_scale, std::abs(d), static_cast<uint8_t>(ENG_PTT), delta_far_l2[idx]});
        }
      }
    }
  }

  // 5. Direct Cross-Page PTT Chaining (handles large-stride >= 4KiB / matrix-column / page-hopping PCs)
  if (ip_key != 0) {
    const bool page_hopping = (pche != nullptr && pche->cross_page_streak >= 2);
    const auto* direct_ptt = lookup_ptt_pc(ip_key, page_key);
    if (direct_ptt != nullptr && (page_hopping || std::abs(static_cast<int>(offset) - static_cast<int>(direct_ptt->exit_offset)) <= 2)) {
      uint64_t cur_page = page_key;
      float scale = 1.0f;
      for (std::size_t hop = 0; hop < PTT_CHAIN_DEPTH; ++hop) {
        const auto* pe = (hop == 0) ? direct_ptt : lookup_ptt_pc(ip_key, cur_page);
        if (pe == nullptr || pe->next_page_key == cur_page || pe->next_page_key == page_key) {
          break;
        }
        const uint64_t pf_blk = (pe->next_page_key << 6) | static_cast<uint64_t>(pe->entry_offset & 63);
        const float base_ptt_c = (pe->conf >= 4) ? 0.86f : ((pe->conf == 3) ? 0.74f : 0.50f);
        cands.push_back(Candidate{pf_blk, base_ptt_c * scale, static_cast<int32_t>(hop + 1), static_cast<uint8_t>(ENG_PTT), hop >= 2});
        cur_page = pe->next_page_key;
        scale *= 0.88f;
      }
    }
  }

  // 6. High-Confidence Temporal Miss Correlator (TCT)
  // Walk past blocks already in L1D or in-flight to stay ahead of the OoO MLP window!
  if ((is_demand_miss && high_conf_spatial < 2) || (!is_demand_miss && hit_engine == ENG_TCT)) {
    uint64_t cur = block_key;
    float chain_scale = 1.0f;
    std::size_t emitted = 0;
    std::array<uint64_t, TCT_MAX_WALK> visited{};
    std::size_t n_visited = 0;
    for (std::size_t walk = 0; walk < TCT_MAX_WALK && emitted < TCT_MAX_EMIT; ++walk) {
      const auto* te = lookup_tct(cur);
      if (te == nullptr || te->next_block_key == block_key || te->next_block_key == cur) {
        break;
      }
      bool cycle = false;
      for (std::size_t v = 0; v < n_visited; ++v) {
        if (visited[v] == te->next_block_key) {
          cycle = true;
          break;
        }
      }
      if (cycle) {
        break;
      }
      visited[n_visited++] = te->next_block_key;
      cur = te->next_block_key;

      // Skip already-resident or already-in-flight blocks without wasting an emit slot
      if (is_in_l1d(cur) || find_inflight_demand(cur, now) != nullptr || find_inflight_pf(cur, now) != nullptr) {
        chain_scale *= 0.94f;
        continue;
      }

      const float base_tct_conf = (te->conf >= 4) ? 0.90f : ((te->conf == 3) ? 0.78f : 0.48f);
      const float tct_c = base_tct_conf * chain_scale;
      cands.push_back(Candidate{cur, tct_c, static_cast<int32_t>(walk + 1), static_cast<uint8_t>(ENG_TCT), emitted >= 2});
      ++emitted;
      chain_scale *= 0.90f;
    }
  }

  if (cands.empty()) {
    return;
  }

  std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
    if (std::fabs(a.conf - b.conf) > 1e-4f) {
      return a.conf > b.conf;
    }
    return a.dist < b.dist;
  });

  std::size_t submitted = 0;
  std::array<uint64_t, MAX_ISSUE_DELTAS> seen{};
  for (const auto& cand : cands) {
    if (submitted >= MAX_ISSUE_DELTAS) {
      break;
    }
    bool dup = false;
    for (std::size_t i = 0; i < submitted; ++i) {
      if (seen[i] == cand.block_key) {
        dup = true;
        break;
      }
    }
    if (dup) {
      continue;
    }
    seen[submitted++] = cand.block_key;
    submit_candidate(cand.block_key, cand.conf, cand.engine, cand.force_l2_only, now);
  }
}

void my_prefetcher::submit_candidate(uint64_t pf_block_key, float conf, uint8_t engine, bool force_l2_only, time_point now)
{
  const float eng_acc = (engine < ENG_COUNT) ? rt_eng_acc_[engine] : 0.72f;

  // Adaptive L1D confidence threshold driven by real-time L1D accuracy
  float conf_l1 = 0.65f;
  if (rt_l1_acc_ >= 0.80f) {
    conf_l1 = 0.50f;
  } else if (rt_l1_acc_ < 0.65f) {
    conf_l1 = 0.80f;
  }

  float conf_l2 = 0.25f;
  if (rt_l2_acc_ < 0.12f) {
    conf_l2 = 0.72f;
  } else if (rt_l2_acc_ < 0.25f) {
    conf_l2 = 0.45f;
  }

  if (eng_acc < 0.22f) {
    conf_l1 = 1.01f;
    conf_l2 = std::max(conf_l2, 0.68f);
  } else if (eng_acc < 0.45f) {
    conf_l1 = std::max(conf_l1, 0.82f);
  }

  if (conf < conf_l2) {
    return;
  }

  bool fill_l1 = (!force_l2_only) && (conf >= conf_l1) && (rt_l1_acc_ >= 0.48f);

  // L2C-only Latency Gate: only suppress L2-only prefetches when BOTH prefetch and demand latency
  // indicate L2C residency (< 24 cycles, e.g. L2-fitting working set).
  const bool dram_bound = (avg_pf_lat_ >= 24U || avg_demand_lat_ >= 24U);
  if (!fill_l1 && !dram_bound) {
    return;
  }

  // Exact L1D residency filter
  if (is_in_l1d(pf_block_key)) {
    ++stat_filtered_l1_;
    return;
  }

  // In-flight demand or L1 prefetch filter (prevents redundant PQ/tag-check waste under OoO MLP)
  if (find_inflight_demand(pf_block_key, now) != nullptr || find_inflight_pf(pf_block_key, now) != nullptr) {
    ++stat_filtered_inflight_;
    return;
  }

  // Recent L2 prefetch deduplication (allow promotion to L1 only after short cooldown)
  if (const auto* r2 = find_recent_l2_pf(pf_block_key); r2 != nullptr) {
    const uint64_t age = elapsed_cycles(r2->issue_time, now);
    if ((!fill_l1 && age < RECENT_L2_DEDUP_CYCLES) || (fill_l1 && age < 8ULL)) {
      ++stat_filtered_l2_;
      return;
    }
  }

  // MSHR protection: if MSHR is nearly saturated (>= 15/16), defer into PB instead of
  // clogging inflight_tag_check and stalling demand loads.
  const double mshr_occ = intern_->get_mshr_occupancy_ratio();
  if (mshr_occ >= 0.93) {
    enqueue_pb(pf_block_key, fill_l1, conf, engine, now);
    return;
  }
  if (fill_l1 && mshr_occ >= 0.88 && dram_bound && conf < 0.80f) {
    fill_l1 = false;
  }

  if (!try_issue_prefetch(pf_block_key, fill_l1, engine, now)) {
    enqueue_pb(pf_block_key, fill_l1, conf, engine, now);
  }
}

bool my_prefetcher::try_issue_prefetch(uint64_t pf_block_key, bool fill_l1, uint8_t engine, time_point now)
{
  const champsim::address pf_addr{champsim::block_number{pf_block_key}};
  const bool accepted = prefetch_line(pf_addr, fill_l1, 0);
  if (!accepted) {
    pb_backoff_until_ = now + static_cast<int64_t>(PB_BACKOFF_CYCLES) * intern_->clock_period;
    pb_backoff_active_ = true;
    return false;
  }

  pb_backoff_active_ = false;
  if (fill_l1) {
    record_inflight_pf(pf_block_key, now, engine);
    if (engine < ENG_COUNT) {
      ++stat_issued_l1_[engine];
    }
  } else {
    record_recent_l2_pf(pf_block_key, now, engine);
    if (engine < ENG_COUNT) {
      ++stat_issued_l2_[engine];
    }
  }
  return true;
}

void my_prefetcher::enqueue_pb(uint64_t pf_block_key, bool fill_l1, float conf, uint8_t engine, time_point now)
{
  PbEntry* victim = nullptr;
  for (auto& e : pb_) {
    if (e.valid && e.block_key == pf_block_key) {
      if (conf > e.conf || (fill_l1 && !e.fill_l1)) {
        e.conf = std::max(e.conf, conf);
        e.fill_l1 = e.fill_l1 || fill_l1;
        e.engine = engine;
        e.enqueue_time = now;
      }
      return;
    }
    if (!e.valid || elapsed_cycles(e.enqueue_time, now) > PB_MAX_AGE_CYCLES) {
      e.valid = false;
      if (victim == nullptr) {
        victim = &e;
      }
    }
  }

  if (victim == nullptr) {
    victim = &pb_[0];
    for (auto& e : pb_) {
      if ((!e.fill_l1 && victim->fill_l1) || (e.fill_l1 == victim->fill_l1 && e.conf < victim->conf)) {
        victim = &e;
      }
    }
    if ((victim->fill_l1 && !fill_l1) || (victim->fill_l1 == fill_l1 && victim->conf >= conf)) {
      return;
    }
  }

  victim->valid = true;
  victim->block_key = pf_block_key;
  victim->fill_l1 = fill_l1;
  victim->conf = conf;
  victim->engine = engine;
  victim->enqueue_time = now;
}

void my_prefetcher::drain_pb(time_point now, std::size_t max_issue)
{
  if (pb_backoff_active_ && now < pb_backoff_until_) {
    return;
  }
  if (intern_->get_mshr_occupancy_ratio() >= 0.93) {
    return;
  }

  const bool dram_bound = (avg_pf_lat_ >= 24U || avg_demand_lat_ >= 24U);
  std::size_t issued = 0;
  while (issued < max_issue) {
    PbEntry* best = nullptr;
    for (auto& e : pb_) {
      if (!e.valid) {
        continue;
      }
      if (elapsed_cycles(e.enqueue_time, now) > PB_MAX_AGE_CYCLES || is_in_l1d(e.block_key) || find_inflight_demand(e.block_key, now) != nullptr ||
          find_inflight_pf(e.block_key, now) != nullptr) {
        e.valid = false;
        continue;
      }
      if (!e.fill_l1) {
        if (!dram_bound) {
          e.valid = false;
          continue;
        }
        if (const auto* r2 = find_recent_l2_pf(e.block_key); r2 != nullptr && elapsed_cycles(r2->issue_time, now) < RECENT_L2_DEDUP_CYCLES) {
          e.valid = false;
          continue;
        }
      }
      if (best == nullptr || (e.fill_l1 && !best->fill_l1) || (e.fill_l1 == best->fill_l1 && e.conf > best->conf)) {
        best = &e;
      }
    }
    if (best == nullptr) {
      break;
    }

    bool fill_l1 = best->fill_l1;
    if (fill_l1 && rt_l1_acc_ < 0.48f) {
      if (!dram_bound) {
        best->valid = false;
        continue;
      }
      fill_l1 = false;
    }

    if (!try_issue_prefetch(best->block_key, fill_l1, best->engine, now)) {
      break;
    }
    best->valid = false;
    ++issued;
  }
}

uint32_t my_prefetcher::prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool useful_prefetch, access_type type,
                                                 uint32_t metadata_in)
{
  ensure_initialized();
  if (type != access_type::LOAD) {
    return metadata_in;
  }

  const time_point now = intern_->current_time;
  maybe_update_epoch(now);

  // Flow 4: Subsequent hit on non-prefetched line -> drain PB and return quickly
  if (cache_hit != 0 && !useful_prefetch) {
    drain_pb(now, 1);
    return metadata_in;
  }

  const champsim::block_number block{addr};
  const champsim::page_number page{addr};
  const uint64_t block_key = block.to<uint64_t>();
  const uint64_t page_key = page.to<uint64_t>();
  const int8_t offset = static_cast<int8_t>(champsim::page_offset{addr}.to<uint64_t>() / BLOCK_SIZE);
  const uint64_t ip_key = ip.to<uint64_t>();

  if (cache_hit == 0) {
    // --- Flow 1: Demand Miss ---
    if (auto* pf = find_inflight_pf(block_key, now); pf != nullptr && !pf->merged_useful) {
      pf->merged_useful = true;
      ++l1_useful_epoch_;
      if (pf->engine < ENG_COUNT) {
        ++eng_useful_epoch_[pf->engine];
      }
    }

    if (auto* r2 = find_recent_l2_pf(block_key); r2 != nullptr && !r2->used) {
      r2->used = true;
      ++l2_useful_epoch_;
      if (r2->engine < ENG_COUNT) {
        ++eng_useful_epoch_[r2->engine];
      }
    }

    record_inflight_demand(block_key, ip_key, now);

    // Train Temporal Miss Correlator on cross-page or irregular-jump misses
    if (has_last_irreg_miss_) {
      const int64_t diff = static_cast<int64_t>(block_key) - static_cast<int64_t>(last_irreg_miss_block_);
      if (page_key != last_irreg_miss_page_ || diff < -4 || diff > 4) {
        update_tct(last_irreg_miss_block_, block_key);
      }
    }
    has_last_irreg_miss_ = true;
    last_irreg_miss_block_ = block_key;
    last_irreg_miss_page_ = page_key;

    record_history_and_ptt(block_key, page_key, offset, ip_key, now);
    generate_and_issue(block_key, page_key, offset, ip_key, true, static_cast<uint8_t>(ENG_NONE), now);
  } else {
    // --- Flow 3: First Hit on Prefetched Cache Line (useful_prefetch == true) ---
    uint64_t fetch_lat = avg_fetch_lat_;
    uint8_t hit_engine = static_cast<uint8_t>(ENG_NONE);
    if (auto* line = find_in_l1d(block_key); line != nullptr) {
      if (line->fetch_latency > 0) {
        fetch_lat = line->fetch_latency;
      }
      hit_engine = line->engine;
      if (line->is_prefetch && !line->used) {
        line->used = true;
        ++l1_useful_epoch_;
        if (line->engine < ENG_COUNT) {
          ++eng_useful_epoch_[line->engine];
        }
      }
    }

    // Keep TCT chain state coherent on useful TCT hits
    if (hit_engine == ENG_TCT) {
      if (has_last_irreg_miss_ && last_irreg_miss_block_ != block_key) {
        update_tct(last_irreg_miss_block_, block_key);
      }
      has_last_irreg_miss_ = true;
      last_irreg_miss_block_ = block_key;
      last_irreg_miss_page_ = page_key;
    }

    train_timely_deltas(block_key, page_key, offset, ip_key, now, fetch_lat);
    record_history_and_ptt(block_key, page_key, offset, ip_key, now);
    generate_and_issue(block_key, page_key, offset, ip_key, false, hit_engine, now);
  }

  return metadata_in;
}

uint32_t my_prefetcher::prefetcher_cache_fill(champsim::address addr, long set, long way, uint8_t prefetch, champsim::address evicted_addr,
                                              uint32_t metadata_in)
{
  ensure_initialized();
  const time_point now = intern_->current_time;
  maybe_update_epoch(now);

  const champsim::block_number block{addr};
  const champsim::page_number page{addr};
  const uint64_t block_key = block.to<uint64_t>();
  const uint64_t page_key = page.to<uint64_t>();
  const int8_t offset = static_cast<int8_t>(champsim::page_offset{addr}.to<uint64_t>() / BLOCK_SIZE);

  auto* dem = find_inflight_demand(block_key, now);
  auto* pf = find_inflight_pf(block_key, now);

  uint64_t lat_cycles = 0;
  uint8_t pf_engine = static_cast<uint8_t>(ENG_NONE);
  if (pf != nullptr) {
    lat_cycles = elapsed_cycles(pf->issue_time, now);
    pf_engine = pf->engine;
    if (lat_cycles > 0 && lat_cycles <= 1000) {
      avg_pf_lat_ = static_cast<uint32_t>((7ULL * avg_pf_lat_ + lat_cycles) / 8ULL);
    }
  } else if (dem != nullptr) {
    lat_cycles = elapsed_cycles(dem->demand_time, now);
    if (lat_cycles > 0 && lat_cycles <= 1000) {
      avg_demand_lat_ = static_cast<uint32_t>((7ULL * avg_demand_lat_ + lat_cycles) / 8ULL);
    }
  }

  if (way >= 0 && static_cast<uint32_t>(way) < num_ways_ && set >= 0 && static_cast<uint32_t>(set) < num_sets_) {
    auto& slot = shadow_[static_cast<std::size_t>(set) * static_cast<std::size_t>(num_ways_) + static_cast<std::size_t>(way)];

    if (slot.valid && slot.is_prefetch && !slot.used) {
      ++l1_useless_epoch_;
      if (slot.engine < ENG_COUNT) {
        ++eng_useless_epoch_[slot.engine];
      }
    }

    slot.valid = true;
    slot.block_key = block_key;
    slot.is_prefetch = (prefetch != 0);
    slot.used = false;
    slot.engine = (prefetch != 0) ? pf_engine : static_cast<uint8_t>(ENG_NONE);
    slot.fetch_latency = static_cast<uint32_t>(std::min<uint64_t>(lat_cycles, 10000ULL));
  }

  if (prefetch == 0) {
    if (pf != nullptr) {
      if (!pf->merged_useful) {
        ++l1_useful_epoch_;
        if (pf->engine < ENG_COUNT) {
          ++eng_useful_epoch_[pf->engine];
        }
      }
      pf->valid = false;
    }
    if (dem != nullptr) {
      train_timely_deltas(block_key, page_key, offset, dem->ip_key, dem->demand_time, lat_cycles);
      dem->valid = false;
    }
  } else {
    if (pf != nullptr) {
      pf->valid = false;
    }
  }

  return metadata_in;
}

void my_prefetcher::prefetcher_cycle_operate()
{
  ensure_initialized();
  const time_point now = intern_->current_time;
  drain_pb(now, 2);
}

void my_prefetcher::prefetcher_final_stats()
{
  fmt::print("[my_prefetcher] L1D_issued: delta={} ptt={} tct={} | L2C_issued: delta={} ptt={} tct={} | filtered: l1={} inflight={} l2={}\n",
             stat_issued_l1_[ENG_DELTA], stat_issued_l1_[ENG_PTT], stat_issued_l1_[ENG_TCT], stat_issued_l2_[ENG_DELTA], stat_issued_l2_[ENG_PTT],
             stat_issued_l2_[ENG_TCT], stat_filtered_l1_, stat_filtered_inflight_, stat_filtered_l2_);
}
