#ifndef BRANCH_MY_PERCEPTRON_H
#define BRANCH_MY_PERCEPTRON_H

/*
 * my_perceptron : TAGE-SC-L style predictor
 *   - TAGE  : bimodal base + NHIST partially tagged tables indexed with
 *             geometric global history lengths (folded histories)
 *   - L     : loop predictor (captures regular loop exits)
 *   - SC    : perceptron-like statistical corrector (GEHL sums over
 *             bias / global / path / 3 kinds of local history / IMLI)
 *             that can revert the TAGE prediction when TAGE is
 *             statistically wrong.
 */

#include <array>
#include <cstdint>
#include <vector>

#include "modules.h"

class my_perceptron : champsim::modules::branch_predictor
{
public:
  using branch_predictor::branch_predictor;

  void initialize_branch_predictor();
  bool predict_branch(champsim::address ip, champsim::address predicted_target, bool always_taken, uint8_t branch_type);
  void last_branch_result(champsim::address ip, champsim::address branch_target, bool taken, uint8_t branch_type);

private:
  // ----------------------------------------------------------------- TAGE
  static constexpr int NHIST = 26;     // number of tagged tables
  static constexpr int LOGG = 13;      // log2 entries per tagged table
  static constexpr int MINHIST = 4;
  static constexpr int MAXHIST = 3000;
  static constexpr int LOGB = 15;      // bimodal size
  static constexpr int CWIDTH = 3;     // tagged counter width
  static constexpr int UMAX = 3;       // useful counter max (2 bits)
  static constexpr int HISTBUFLEN = 8192;
  static constexpr int PHISTWIDTH = 27;
  static constexpr int LOGUSEALT = 6;
  static constexpr int ALTWIDTH = 5;
  static constexpr int BORNTICK = 1024;

  struct folded_history {
    uint32_t comp = 0;
    int clength = 1, olength = 0, outpoint = 0;
    void init(int original_length, int compressed_length)
    {
      comp = 0;
      olength = original_length;
      clength = compressed_length;
      outpoint = olength % clength;
    }
    void update(const uint8_t* h, uint32_t pt)
    {
      comp = (comp << 1) ^ h[pt & (HISTBUFLEN - 1)];
      comp ^= static_cast<uint32_t>(h[(pt + olength) & (HISTBUFLEN - 1)]) << outpoint;
      comp ^= (comp >> clength);
      comp &= (1u << clength) - 1;
    }
  };

  struct gentry {
    int8_t ctr = 0;
    uint8_t u = 0;
    uint16_t tag = 0;
  };

  std::array<int, NHIST + 1> m{};  // history lengths
  std::array<int, NHIST + 1> TB{}; // tag widths
  std::array<std::vector<gentry>, NHIST + 1> gtable;
  std::vector<int8_t> btable;
  std::array<int8_t, 1 << LOGUSEALT> use_alt_on_na{};
  std::array<folded_history, NHIST + 1> ch_i, ch_t0, ch_t1;
  std::array<uint8_t, HISTBUFLEN> ghist{};
  uint32_t ptghist = 0;
  uint64_t phist = 0;
  int TICK = 0;
  uint64_t seed = 0x2545F4914F6CDD1DULL;

  // ---------------------------------------------------------------- loop
  static constexpr int LOGL = 8; // 256 entries, 4-way
  static constexpr int LOOPWIDTH = 14;
  static constexpr int LOOPTAG = 14;
  static constexpr int CONFLOOP = 15;
  struct lentry {
    uint16_t nbiter = 0, curriter = 0, tag = 0;
    uint8_t confid = 0, age = 0;
    bool dir = false;
  };
  std::vector<lentry> ltable;
  int8_t WITHLOOP = -1;

  // ------------------------------------------------------- stat. corrector
  static constexpr int LOGBIAS = 13;
  static constexpr int LOGSC = 12;
  static constexpr int PERCWIDTH = 6;
  static constexpr int LOGSIZEUP = 8;
  static constexpr int WIDTHRES = 12;
  static constexpr int WIDTHRESP = 8;
  static constexpr int CONFWIDTH = 7;
  static constexpr int NLOCAL = 1024;
  static constexpr int NSECLOCAL = 16;
  static constexpr int NTLOCAL = 16;

  static constexpr int GNB = 4;
  static constexpr std::array<int, GNB> Gm{40, 24, 13, 7};
  static constexpr int PNB = 3;
  static constexpr std::array<int, PNB> Pm{25, 16, 9};
  static constexpr int LNB = 4;
  static constexpr std::array<int, LNB> Lm{16, 11, 6, 3};
  static constexpr int SNB = 3;
  static constexpr std::array<int, SNB> Sm{16, 11, 6};
  static constexpr int TNB = 2;
  static constexpr std::array<int, TNB> Tm{9, 4};
  static constexpr int INB = 2;
  static constexpr std::array<int, INB> Im{10, 4};

  std::vector<int8_t> Bias, BiasSK, BiasBank;
  std::array<std::vector<int8_t>, GNB> GGEHL;
  std::array<std::vector<int8_t>, PNB> PGEHL;
  std::array<std::vector<int8_t>, LNB> LGEHL;
  std::array<std::vector<int8_t>, SNB> SGEHL;
  std::array<std::vector<int8_t>, TNB> TGEHL;
  std::array<std::vector<int8_t>, INB> IGEHL;
  std::vector<int> Pupdatethreshold;
  int updatethreshold = 35 << 3;
  int8_t FirstH = 0, SecondH = 0;

  uint64_t GHIST = 0;
  std::vector<uint64_t> L_shist;
  std::array<uint64_t, NSECLOCAL> S_slhist{};
  std::array<uint64_t, NTLOCAL> T_slhist{};
  uint64_t IMLIcount = 0;
  static constexpr int NBACKWARD = 1 << 14;
  std::vector<uint8_t> backward;

  // ------------------------------------------- per-prediction saved state
  bool have_pred = false;
  uint64_t pred_pc = 0;
  std::array<uint32_t, NHIST + 1> GI{};
  std::array<uint16_t, NHIST + 1> GTAG{};
  uint32_t BI = 0;
  int HitBank = 0, AltBank = 0;
  bool LongestMatchPred = false, alttaken = false, tage_pred = false;
  bool HighConf = false, MedConf = false, LowConf = false;
  // loop
  int LHIT = -1, LIDX = 0;
  bool LVALID = false, predloop = false;
  // SC
  bool pred_inter = false, SCPRED = false, final_pred = false;
  int LSUM = 0, THRES = 0;
  uint32_t IndBias = 0, IndBiasSK = 0, IndBiasBank = 0, IndUpd = 0;
  std::array<uint32_t, GNB> idxG{};
  std::array<uint32_t, PNB> idxP{};
  std::array<uint32_t, LNB> idxL{};
  std::array<uint32_t, SNB> idxS{};
  std::array<uint32_t, TNB> idxT{};
  std::array<uint32_t, INB> idxI{};

  // ------------------------------------------------------------- helpers
  uint32_t rnd();
  static void ctrupdate(int8_t& ctr, bool taken, int nbits);
  uint32_t F(uint64_t A, int size, int bank) const;
  uint32_t gindex(uint64_t pc, int bank) const;
  uint16_t gtag(uint64_t pc, int bank) const;
  void predict_conditional(uint64_t pc);
  bool get_loop(uint64_t pc);
  void loop_update(bool taken, bool alloc, uint64_t pc);
  void tage_update(bool taken);
  void sc_update(bool taken);
  void history_update(uint64_t pc, uint64_t target, bool taken, uint8_t branch_type);

  template <std::size_t N>
  int gehl_predict(const std::array<std::vector<int8_t>, N>& tabs, const std::array<int, N>& len, uint64_t hist, uint64_t pcx,
                   std::array<uint32_t, N>& idx) const;
  template <std::size_t N>
  static void gehl_update(std::array<std::vector<int8_t>, N>& tabs, const std::array<uint32_t, N>& idx, bool taken);
};

#endif
