#ifndef PREFETCHER_MY_PREFETCHER_H
#define PREFETCHER_MY_PREFETCHER_H

#include <array>
#include <cstdint>
#include <vector>

#include "champsim.h"
#include "modules.h"

class my_prefetcher : public champsim::modules::prefetcher
{
public:
  using prefetcher::prefetcher;

  uint32_t prefetcher_cache_operate(champsim::address addr, champsim::address ip, uint8_t cache_hit, bool useful_prefetch, access_type type,
                                   uint32_t metadata_in);
  uint32_t prefetcher_cache_fill(champsim::address addr, long set, long way, uint8_t prefetch, champsim::address evicted_addr, uint32_t metadata_in);
  void prefetcher_initialize();
  void prefetcher_final_stats();

private:
  static constexpr auto invalid = UINT64_MAX;
  static constexpr uint64_t request_timeout = 1024;
  static constexpr uint64_t history_timeout = 4096;
  static constexpr int max_step = 65536;
  static constexpr int baseline_penalty_limit = 6;
  static constexpr uint64_t probe_interval = 4096;

  struct History {
    uint64_t key = invalid;
    uint64_t since = 0;
    uint64_t last_block = 0;
    uint64_t last_time = 0;
    int last_delta = 0;
    int older_delta = 0;
    int interval = 0;
    int stream_latency = 0;
    int lead = 2;
    int late_score = 0;
    int stride_confidence = 0;
    int alternating_confidence = 0;
    int cross_page = 0;
    int quality = 0;
    uint64_t last_outcome = 0;
    uint64_t last_probe = 0;
    int baseline_penalty = 0;
    int run_length = 1;
    int expected_run = 0;
    int run_score = 0;
    int sequential = 0;
  };

  struct PageLink {
    uint64_t pc = invalid;
    uint64_t page = invalid;
    uint64_t target = invalid;
    int step = 0;
    int confidence = 0;
  };
  std::vector<PageLink> links = std::vector<PageLink>(16384);
  PageLink& link_for(uint64_t pc, uint64_t page);
  void train_link(uint64_t pc, const History& h, uint64_t block, uint64_t now);

  // One ordered chain per static load, indexed by the source line.
  struct Edge {
    uint64_t pc = invalid;
    uint64_t block = invalid;
    uint64_t target = invalid;
    int confidence = 0;
  };
  std::vector<Edge> edges = std::vector<Edge>(65536);
  Edge& edge_for(uint64_t pc, uint64_t block);
  void learn_edge(uint64_t pc, const History& h, uint64_t block, uint64_t now);
  bool follow(uint64_t pc, uint64_t block, uint64_t now, uint32_t metadata);

  struct Prediction {
    int first = 0;
    int second = 0;
    int confidence = 0;
    bool stays_in_page = true;
  };

  struct Transition {
    uint64_t pc = invalid;
    int previous = 0;
    int next = 0;
    int confidence = 0;
    int crossings = 0;
  };

  enum class State : uint8_t { empty, demand, pending, late, prefetched, resident };
  enum class Source : uint8_t { baseline, pc, page };

  struct Line {
    uint64_t block = invalid;
    uint64_t time = 0;
    uint64_t owner = 0;
    State state = State::empty;
    Source source = Source::baseline;
  };

  struct Outcomes {
    uint64_t issued = 0;
    uint64_t timely = 0;
    uint64_t unused = 0;
    uint64_t suppressed = 0;
  };

  std::array<History, 1024> pc_history{};
  std::array<History, 256> page_history{};
  std::array<Transition, 1024> pc_transitions{};
  std::vector<Line> lines = std::vector<Line>(8192);
  std::array<Outcomes, 3> outcomes{};
  std::vector<uint64_t> residents;
  int latency = 24;

  static std::size_t index(uint64_t key, std::size_t size);
  static Prediction train(History& history, uint64_t key, uint64_t block, uint64_t now, bool page_local);
  Transition& transition(uint64_t pc, int delta);
  Prediction correlate(uint64_t pc, const History& history, uint64_t block, uint64_t now);
  uint64_t cycle() const;
  History& lookup(Source source, uint64_t key);
  Line& line_at(uint64_t block);
  bool tracked(const Line& entry, uint64_t block, uint64_t now) const;
  void feedback(const Line& line, State outcome);
  void observe(uint64_t block, uint64_t now, bool hit, bool useful);
  bool issue(uint64_t block, uint64_t now, Source source, uint64_t owner, uint32_t metadata);
};

#endif
