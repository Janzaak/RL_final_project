#include "telemetry.h"
#include <cstdlib>

namespace telemetry {
namespace {
constexpr std::size_t block = 16;
constexpr std::size_t pitch = block * channels;

template<std::size_t S>
inline void filter_row(std::size_t count, std::int32_t* dst, const std::int32_t* p0,
                       const std::int32_t* p1, const std::int32_t* p2, const std::int32_t* p3)
{
  for (std::size_t i = 0; i < count; ++i)
    dst[i] = condition(p0[i], p1[i], p2[i], p3[i], S, i % channels);
}
struct Ring {
  alignas(64) std::int32_t rows[history][pitch];
  std::int32_t* at(std::size_t t) { return rows[t % history]; }
  template<std::size_t S>
  void consume(std::size_t t, std::size_t count, std::int32_t* dst) {
    filter_row<S>(count, dst, at(t), at(t-1), at(t-2), at(t-3));
  }
};
}

void analyze(const Input& input, Output& output)
{
  static_assert(block == group_size);
  const auto groups = (input.devices + group_size - 1) / group_size;
  const auto stride = input.devices * channels;
  Ring a, b, c;
  for (std::size_t d = 0; d < input.devices; d += block) {
    const auto count = std::min(block, input.devices-d) * channels;
    for (std::size_t t = 3; t < input.times; ++t) {
      const auto* p = input.data.data() + t*stride + d*channels;
      filter_row<0>(count, a.at(t), p, p-stride, p-2*stride, p-3*stride);
      if (t >= 6) a.consume<1>(t, count, b.at(t));
      if (t >= 9) b.consume<2>(t, count, c.at(t));
      if (t < first_output) continue;
      Health h;
      auto* out = output.filtered.data() + (t-first_output)*stride + d*channels;
      for (std::size_t i = 0; i < count; i += channels) {
        std::int32_t risk = 0;
        for (std::size_t ch = 0; ch < channels; ++ch) {
          const auto j = i + ch;
          const auto value = condition(c.at(t)[j], c.at(t-1)[j], c.at(t-2)[j],
                                       c.at(t-3)[j], 3, ch);
          out[j] = value;
          risk += std::abs(value);
        }
        const auto device = d + i/channels;
        h.total_risk += risk;
        h.alert_devices += risk > std::int32_t(600*channels + (19*device) % (400*channels));
        h.peak_risk = std::max(h.peak_risk, risk);
      }
      output.report[(t-first_output)*groups + d/group_size] = h;
    }
  }
}
} // namespace telemetry
