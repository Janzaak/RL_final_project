#include "my_prefetcher.h"

#include <algorithm>
#include <iostream>

#include "cache.h"

namespace
{
const uint64_t lines_per_page = PAGE_SIZE / BLOCK_SIZE;
}

void my_prefetcher::prefetcher_initialize()
{
  residents.assign(static_cast<std::size_t>(intern_->NUM_SET) * intern_->NUM_WAY, invalid);
}

std::size_t my_prefetcher::index(uint64_t key, std::size_t size)
{
  key ^= key >> 17;
  key *= 0x9e3779b97f4a7c15ULL;
  return static_cast<std::size_t>((key ^ (key >> 32)) & (size - 1));
}

my_prefetcher::Prediction my_prefetcher::train(History& history, uint64_t key, uint64_t block, uint64_t now, bool page_local)
{
  if (history.key != key || now - history.last_time >= history_timeout) {
    history = History{};
    history.key = key;
    history.since = now;
    history.last_block = block;
    history.last_time = now;
    return {};
  }

  // Several byte loads often touch one line. Only changes of line establish a delta.
  if (block == history.last_block) {
    return {};
  }

  const auto delta = static_cast<int64_t>(block) - static_cast<int64_t>(history.last_block);
  // Learn burst lengths from changes of cache line, including the
  // discontinuity between two unrelated rows or two physical pages.
  if (!page_local) {
    history.sequential = std::clamp(history.sequential + (delta == 1 ? 1 : -2), 0, 16);
    if (delta == 1) {
      history.run_length = std::min(65, history.run_length + 1);
    } else {
      const int length = history.run_length;
      if (length == history.expected_run) {
        history.run_score = std::min(7, history.run_score + 1);
      } else if (history.run_score > 1) {
        history.run_score -= 2;
      } else {
        history.expected_run = length;
        history.run_score = 1;
      }
      history.run_length = 1;
    }
  }

  if (delta < -max_step || delta > max_step) {
    history.last_delta = 0;
    history.older_delta = 0;
    history.stride_confidence = 0;
    history.alternating_confidence = 0;
    history.cross_page = 0;
    history.interval = 0;
    history.last_block = block;
    history.last_time = now;
    return {};
  }

  const auto gap = static_cast<int>(std::max<uint64_t>(1, now - history.last_time));
  history.interval = history.interval == 0 ? gap : (3 * history.interval + gap + 2) / 4;

  const bool local_step = delta >= -8 && delta <= 8 && block / lines_per_page == history.last_block / lines_per_page;
  const bool stride = delta == history.last_delta;
  const bool alternating = delta == history.older_delta && delta != history.last_delta;
  history.stride_confidence = stride ? std::min(7, history.stride_confidence + 1) : std::max(0, history.stride_confidence - 2);
  history.alternating_confidence =
      alternating ? std::min(7, history.alternating_confidence + 1) : std::max(0, history.alternating_confidence - 2);

  if (!stride) {
    history.cross_page = 0;
  } else if (block / lines_per_page != history.last_block / lines_per_page) {
    history.cross_page = std::min(2, history.cross_page + 1);
  }

  history.older_delta = history.last_delta;
  history.last_delta = static_cast<int>(delta);
  history.last_block = block;
  history.last_time = now;

  // A small repeated delta within a page is usable at low degree.
  // Keep the stricter threshold for jumps between pages.
  if (stride && history.stride_confidence >= (local_step ? 1 : 3)) {
    return {history.last_delta, history.last_delta, history.stride_confidence, page_local || history.cross_page < 2};
  }
  if (alternating && history.alternating_confidence >= 4 && history.last_delta + history.older_delta != 0) {
    return {history.older_delta, history.last_delta, history.alternating_confidence, true};
  }
  return {};
}

my_prefetcher::Transition& my_prefetcher::transition(uint64_t pc, int delta)
{
  return pc_transitions[index(pc ^ (static_cast<uint64_t>(static_cast<uint32_t>(delta)) << 23), pc_transitions.size())];
}

my_prefetcher::Prediction my_prefetcher::correlate(uint64_t pc, const History& history, uint64_t block, uint64_t now)
{
  if (history.key != pc || block == history.last_block || now - history.last_time >= history_timeout) {
    return {};
  }

  const auto difference = static_cast<int64_t>(block) - static_cast<int64_t>(history.last_block);
  if (difference < -max_step || difference > max_step) {
    return {};
  }
  const auto delta = static_cast<int>(difference);

  // Cache recurring transitions, such as the address jump at the end of a row.
  // A competing successor must displace the old one before it can predict.
  if (history.last_delta != 0) {
    auto& learned = transition(pc, history.last_delta);
    const bool crossed = block / lines_per_page != history.last_block / lines_per_page;
    if (learned.pc != pc || learned.previous != history.last_delta || learned.confidence == 0) {
      learned = {pc, history.last_delta, delta, 1, crossed ? 1 : 0};
    } else if (learned.next == delta) {
      learned.confidence = std::min(7, learned.confidence + 1);
      learned.crossings = std::min(2, learned.crossings + static_cast<int>(crossed));
    } else {
      learned.confidence = std::max(0, learned.confidence - 2);
    }
  }

  const auto& next = transition(pc, delta);
  if (next.pc == pc && next.previous == delta && next.confidence >= 5 && next.next != -delta) {
    return {next.next, 0, next.confidence, next.crossings < 2};
  }
  return {};
}

my_prefetcher::PageLink& my_prefetcher::link_for(uint64_t pc, uint64_t page)
{
  return links[index(page ^ (pc * 0x9e3779b97f4a7c15ULL), links.size())];
}

void my_prefetcher::train_link(uint64_t pc, const History& h, uint64_t block, uint64_t now)
{
  if (h.key != pc || now - h.last_time >= history_timeout)
    return;
  const auto old_page = h.last_block / lines_per_page;
  if (block / lines_per_page == old_page)
    return;

  // Check a wrap using page offsets. Adjacent virtual pages can have
  // unrelated physical numbers, so learn the destination from demand.
  const int step = h.last_delta;
  const int span = static_cast<int>(lines_per_page);
  const int offset = static_cast<int>(h.last_block % lines_per_page) + step;
  auto& link = link_for(pc, old_page);
  const bool match = link.pc == pc && link.page == old_page;
  if (h.stride_confidence < 2 || step < -8 || step > 8 ||
      (offset >= 0 && offset < span) || (offset + span) % span != static_cast<int>(block % lines_per_page)) {
    if (match)
      link.confidence = std::max(0, link.confidence - 1);
    return;
  }
  if (!match || link.confidence == 0) {
    link = {pc, old_page, block, step, 1};
  } else if (link.target == block && link.step == step) {
    link.confidence = std::min(5, link.confidence + 1);
  } else {
    link.confidence = std::max(0, link.confidence - 2);
  }
}

my_prefetcher::Edge& my_prefetcher::edge_for(uint64_t pc, uint64_t block)
{
  return edges[index(block ^ (pc * 0x9e3779b97f4a7c15ULL), edges.size())];
}

void my_prefetcher::learn_edge(uint64_t pc, const History& h, uint64_t block, uint64_t now)
{
  if (pc == 0 || h.key != pc || now - h.last_time >= history_timeout || h.last_block == block)
    return;

  auto& edge = edge_for(pc, h.last_block);
  if (edge.pc != pc || edge.block != h.last_block || edge.confidence == 0) {
    edge = {pc, h.last_block, block, 1};
  } else if (edge.target == block) {
    edge.confidence = std::min(6, edge.confidence + 1);
  } else {
    edge.confidence = std::max(0, edge.confidence - 3);
  }
}

bool my_prefetcher::follow(uint64_t pc, uint64_t block, uint64_t now, uint32_t metadata)
{
  // Prefer repeated non-linear sequences. Walk through resident and
  // outstanding lines, issuing at most two previously unseen targets.
  auto current = block;
  int issued = 0;
  for (int i = 0; i < 7 && issued < 2; ++i) {
    const auto& edge = edge_for(pc, current);
    if (edge.pc != pc || edge.block != current || edge.confidence < 2 || edge.target == block)
      break;
    // Successive lines mapping to one set can evict each other before
    // demand. Do not chase such edges, or displace the triggering line.
    if (edge.target % intern_->NUM_SET == current % intern_->NUM_SET ||
        edge.target % intern_->NUM_SET == block % intern_->NUM_SET)
      break;
    current = edge.target;
    if (!tracked(line_at(current), current, now)) {
      if (!issue(current, now, Source::pc, pc, metadata))
        break;
      ++issued;
    }
  }
  return issued > 0;
}

uint64_t my_prefetcher::cycle() const
{
  return static_cast<uint64_t>(intern_->current_time.time_since_epoch() / intern_->clock_period);
}

my_prefetcher::History& my_prefetcher::lookup(Source source, uint64_t key)
{
  if (source == Source::pc) {
    return pc_history[index(key, pc_history.size())];
  }
  return page_history[index(key, page_history.size())];
}

my_prefetcher::Line& my_prefetcher::line_at(uint64_t block)
{
  return lines[index(block, lines.size())];
}

bool my_prefetcher::tracked(const Line& entry, uint64_t block, uint64_t now) const
{
  if (entry.block != block || entry.state == State::empty) {
    return false;
  }
  return entry.state == State::resident || entry.state == State::prefetched || now - entry.time < request_timeout;
}

void my_prefetcher::feedback(const Line& line, State outcome)
{
  auto& stats = outcomes[static_cast<std::size_t>(line.source)];
  int adjustment = 0;
  switch (outcome) {
  case State::resident:
    ++stats.timely;
    adjustment = 2;
    break;
  case State::late:
    adjustment = 1;
    break;
  case State::empty:
    ++stats.unused;
    adjustment = -3;
    break;
  default:
    return;
  }

  const auto context = line.source == Source::baseline ? Source::pc : line.source;
  auto& history = lookup(context, line.owner);
  if (history.key != line.owner || history.since > line.time) {
    return;
  }
  if (line.source == Source::baseline) {
    // Useful probes reduce the penalty. Only confirmed unused
    // fills build enough evidence to throttle it.
    const int penalty = outcome == State::empty ? 1 : -2;
    history.baseline_penalty = std::clamp(history.baseline_penalty + penalty, 0, baseline_penalty_limit + 4);
  } else {
    history.quality = std::clamp(history.quality + adjustment, -8, 8);
    history.last_outcome = cycle();
    if (outcome == State::empty) {
      history.lead = std::max(2, history.lead - 1);
      history.late_score = 0;
    } else {
      history.late_score = std::max(0, history.late_score + (outcome == State::late ? 3 : -1));
      if (history.late_score >= 6) {
        history.lead = std::min(8, history.lead + 1);
        history.late_score = 0;
      }
    }
  }
}

void my_prefetcher::observe(uint64_t block, uint64_t now, bool hit, bool useful)
{
  auto& entry = line_at(block);
  if (hit) {
    if (entry.block == block && entry.state == State::prefetched && useful) {
      feedback(entry, State::resident);
    }
    entry = {block, now, 0, State::resident};
    return;
  }

  // The same miss can retry or merge. Preserve the first timestamp.
  if (!tracked(entry, block, now) || entry.state == State::resident || entry.state == State::prefetched) {
    entry = {block, now, 0, State::demand};
  } else if (entry.state == State::pending) {
    feedback(entry, State::late);
    entry.state = State::late;
  }
}

bool my_prefetcher::issue(uint64_t block, uint64_t now, Source source, uint64_t owner, uint32_t metadata)
{
  auto& entry = line_at(block);
  // Learn from newly issued requests without ever replacing an earlier
  // request timestamp or a resident line's ownership on a duplicate.
  const bool present = tracked(entry, block, now);
  // Only resident duplicates can refresh LRU immediately. Filter the
  // duplicates whose producer is still outstanding.
  if (present && (source != Source::baseline ||
                  (entry.state != State::resident && entry.state != State::prefetched)))
    return false;

  const champsim::address target{champsim::block_number{block}};
  const auto payload = source == Source::baseline ? metadata : 0;
  if (!prefetch_line(target, true, payload)) {
    return false;
  }

  ++outcomes[static_cast<std::size_t>(source)].issued;
  if (!present)
    entry = {block, now, owner, State::pending, source};
  return true;
}

uint32_t my_prefetcher::prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool useful_prefetch,
                                               access_type type, uint32_t metadata_in)
{
  const auto block = champsim::block_number{addr}.to<uint64_t>();
  const auto successor = (block + 1) & (UINT64_MAX / BLOCK_SIZE);
  const auto pc = ip.to<uint64_t>();
  const auto page = block / lines_per_page;
  const auto now = cycle();

  if (type == access_type::LOAD) {
    auto& by_pc = lookup(Source::pc, pc);
    auto& by_page = lookup(Source::page, page);
    const auto& current = line_at(block);
    // An outstanding demand can trigger many tag checks. Retries can arrive
    // out of order and manufacture bogus reverse strides. Keep the fallback,
    // but train only once for each outstanding block.
    const bool retry = !cache_hit && tracked(current, block, now) &&
                       (current.state == State::demand || current.state == State::late);
    if (!retry && pc != 0)
      train_link(pc, by_pc, block, now);
    const bool changed = !retry && pc != 0 && (by_pc.key != pc || by_pc.last_block != block);
    if (changed)
      learn_edge(pc, by_pc, block, now);
    const auto correlation = retry || pc == 0 ? Prediction{} : correlate(pc, by_pc, block, now);
    auto pc_prediction = retry || pc == 0 ? Prediction{} : train(by_pc, pc, block, now, false);
    if (pc_prediction.confidence == 0) {
      pc_prediction = correlation;
    }
    const auto page_prediction = retry ? Prediction{} : train(by_page, page, block, now, true);
    observe(block, now, cache_hit != 0, useful_prefetch);

    const bool use_pc = pc_prediction.confidence >= page_prediction.confidence;
    const auto prediction = use_pc ? pc_prediction : page_prediction;
    auto& history = use_pc ? by_pc : by_page;
    if (history.quality < 0 && now - history.last_outcome >= request_timeout) {
      history.quality = 0;
    }
    const auto source = use_pc ? Source::pc : Source::page;
    const auto key = use_pc ? pc : page;
    const auto occupied = intern_->get_mshr_occupancy();

    if (changed && (!cache_hit || useful_prefetch) && occupied < 11 && by_pc.quality >= -2 &&
        (pc_prediction.confidence < 3 || pc_prediction.second == 0) &&
        intern_->get_pq_occupancy().back() < 5 && follow(pc, block, now, metadata_in))
      return metadata_in;

    // A PC often scans several consecutive lines, jumps, then scans
    // again. Learn both the tendency to scan and the precise length
    // when it repeats. Start a new scan before its first stride arrives.
    if (pc != 0 && by_pc.key == pc && by_pc.last_block == block && by_pc.sequential >= 9 &&
        by_pc.quality >= -4 && now - by_pc.last_time < request_timeout) {
      const bool fixed = by_pc.expected_run >= 3 && by_pc.expected_run <= 16 && by_pc.run_score >= 3;
      const int remaining = by_pc.expected_run - by_pc.run_length;
      if (fixed && remaining == 0 && by_pc.run_score >= 5) {
        if (tracked(line_at(successor), successor, now))
          issue(successor, now, Source::baseline, pc, metadata_in);
        return metadata_in;
      }
      if ((!cache_hit || useful_prefetch) && !retry && (by_pc.run_length <= 3 || fixed)) {
        const int depth = fixed && remaining > 0 ? std::min(remaining, 5) : 3;
        const int budget = intern_->get_pq_occupancy().back() < 4 ? (by_pc.run_length == 1 ? 3 : 2) : 1;
        int issued = 0;
        for (int offset = 1; offset <= depth && issued < budget; ++offset) {
          const auto candidate = block + static_cast<uint64_t>(offset);
          if (candidate / lines_per_page != page)
            break;
          if (tracked(line_at(candidate), candidate, now))
            continue;
          if (!issue(candidate, now, Source::pc, pc, metadata_in))
            break;
          ++issued;
        }
        if (issued > 0)
          return metadata_in;
        if (fixed && remaining > 0 && tracked(line_at(successor), successor, now)) {
          issue(successor, now, Source::baseline, pc, metadata_in);
          return metadata_in;
        }
      }
    }

    // Leave demand slots free. The near-baseline path below still runs when a
    // new pattern has little evidence or congestion prevents speculation.
    const bool compact = prediction.first >= -8 && prediction.first <= 8 && prediction.first == prediction.second;
    const bool reliable = prediction.confidence >= (compact ? 3 : 5) && prediction.second != 0 && history.quality >= 0;
    // A repeated load on a confirmed forward stream can use a spare slot
    // to extend the stream even when the previous tag check was rejected.
    if (!retry && !prediction.confidence && by_pc.key == pc && by_pc.last_block == block &&
        by_pc.last_delta == 1 && by_pc.stride_confidence >= 3 && by_pc.quality >= 0 &&
        now - by_pc.last_time < request_timeout && occupied < 12 &&
        tracked(line_at(successor), successor, now)) {
      for (uint64_t distance = 2; distance <= 10; ++distance) {
        if ((block + distance) / lines_per_page != page)
          break;
        if (issue(block + distance, now, Source::pc, pc, metadata_in))
          return metadata_in;
      }
    }

    if (prediction.confidence && history.quality >= -4 && occupied + (reliable ? 1 : 3) < intern_->MSHR_SIZE) {
      const int cap = reliable ? 16 : 2;
      const auto queued = intern_->get_pq_occupancy().back();
      const int delay = history.stream_latency ? history.stream_latency : latency;
      const int lookahead = std::clamp(std::max(history.lead, 1 + delay / std::max(1, history.interval)), reliable ? 9 : 1, cap);
      const bool progressing = reliable && compact;
      const int depth = prediction.second == 0 || (occupied >= 12 && !progressing) ? 1 :
                        (queued >= intern_->PQ_SIZE / 2 ? (progressing ? 8 : 1) : lookahead);
      // Cover the nearest holes first. Once a stream is primed, all but
      // the leading edge should already be resident or pending.
      int budget = reliable && occupied < 10 && queued < 4 ? 4 : 1;
      if (!reliable && compact && prediction.confidence >= 2 && occupied < 8 && queued < 3 && history.quality >= 0)
        budget = 2;
      bool sent = false;
      auto stream_page = page;
      auto next = static_cast<int64_t>(block);
      const auto max_block = UINT64_MAX / BLOCK_SIZE;
      for (int step = 0; step < depth && budget > 0; ++step) {
        next += step % 2 == 0 ? prediction.first : prediction.second;
        if (prediction.stays_in_page && (next < 0 || static_cast<uint64_t>(next) / lines_per_page != stream_page)) {
          if (!use_pc || !progressing || stream_page != page)
            break;
          const auto& link = link_for(pc, page);
          if (link.pc != pc || link.page != page || link.confidence < 2 || link.step != prediction.first)
            break;
          next = static_cast<int64_t>(link.target);
          stream_page = link.target / lines_per_page;
        }
        if (next < 0 || static_cast<uint64_t>(next) > max_block)
          break;
        if (issue(static_cast<uint64_t>(next), now, source, key, metadata_in)) {
          sent = true;
          --budget;
        }
      }
      if (sent)
        return metadata_in;
    }

    // Preserve next-line hits, including repeated touches of resident lines.
    // Back off only on new traffic with a sustained history of unused fills.
    if (by_pc.key == pc && by_pc.baseline_penalty >= baseline_penalty_limit &&
        !tracked(line_at(successor), successor, now)) {
      const auto cooldown = probe_interval << (by_pc.baseline_penalty - baseline_penalty_limit);
      if (now - by_pc.last_probe < cooldown) {
        ++outcomes[static_cast<std::size_t>(Source::baseline)].suppressed;
      } else if (issue(successor, now, Source::baseline, pc, metadata_in)) {
        by_pc.last_probe = now;
      }
      return metadata_in;
    }
  }

  issue(successor, now, Source::baseline, type == access_type::LOAD ? pc : 0, metadata_in);
  return metadata_in;
}

uint32_t my_prefetcher::prefetcher_cache_fill(champsim::address addr, long set, long way, uint8_t prefetch, champsim::address,
                                            uint32_t metadata_in)
{
  const auto block = champsim::block_number{addr}.to<uint64_t>();
  auto& entry = line_at(block);
  if (way == intern_->NUM_WAY) {
    if (entry.block == block) {
      entry = {};
    }
    return metadata_in;
  }

  auto& slot = residents[static_cast<std::size_t>(set) * intern_->NUM_WAY + static_cast<std::size_t>(way)];
  if (slot != invalid && slot != block) {
    auto& victim = line_at(slot);
    if (victim.block == slot && (victim.state == State::prefetched || victim.state == State::resident)) {
      if (victim.state == State::prefetched) {
        feedback(victim, State::empty);
      }
      victim = {};
    }
  }
  slot = block;

  const auto now = cycle();
  const bool matched = tracked(entry, block, now);
  if (matched && (entry.state == State::demand || entry.state == State::pending || entry.state == State::late)) {
    const auto elapsed = static_cast<int>(now - entry.time);
    latency = std::clamp((7 * latency + elapsed + 4) / 8, 12, 240);
    if (entry.state != State::demand) {
      auto& h = lookup(entry.source == Source::baseline ? Source::pc : entry.source, entry.owner);
      if (h.key == entry.owner && h.since <= entry.time) {
        const int previous = h.stream_latency ? h.stream_latency : latency;
        h.stream_latency = std::clamp((3 * previous + elapsed + 2) / 4, 12, 240);
      }
    }
  }

  if (prefetch && matched && entry.state == State::pending) {
    entry.state = State::prefetched;
  } else {
    entry = {block, now, 0, State::resident};
  }
  return metadata_in;
}

void my_prefetcher::prefetcher_final_stats()
{
  constexpr std::array names{"next_line", "pc", "page"};
  for (std::size_t i = 0; i < outcomes.size(); ++i) {
    const auto& stats = outcomes[i];
    std::cout << "my_prefetcher " << names[i] << " queued=" << stats.issued << " timely=" << stats.timely
              << " unused=" << stats.unused << " suppressed=" << stats.suppressed << '\n';
  }
}
