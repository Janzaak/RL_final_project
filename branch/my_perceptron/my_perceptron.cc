#include "my_perceptron.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>

#include "instruction.h"

// ===================================================================== utils
uint32_t my_perceptron::rnd()
{
  seed ^= seed << 13;
  seed ^= seed >> 7;
  seed ^= seed << 17;
  return static_cast<uint32_t>(seed);
}

void my_perceptron::ctrupdate(int8_t& ctr, bool taken, int nbits)
{
  if (taken) {
    if (ctr < ((1 << (nbits - 1)) - 1))
      ctr++;
  } else {
    if (ctr > -(1 << (nbits - 1)))
      ctr--;
  }
}

static inline uint64_t fold_bits(uint64_t x, int width)
{
  const uint64_t mask = (1ULL << width) - 1;
  uint64_t r = 0;
  while (x) {
    r ^= x & mask;
    x >>= width;
  }
  return r;
}

static inline uint64_t hist_mask(uint64_t h, int len) { return len >= 64 ? h : (h & ((1ULL << len) - 1)); }

// ================================================================ initialize
void my_perceptron::initialize_branch_predictor()
{
  // geometric history lengths
  m[0] = 0;
  for (int i = 1; i <= NHIST; i++) {
    double r = static_cast<double>(i - 1) / (NHIST - 1);
    m[i] = static_cast<int>(MINHIST * std::pow(static_cast<double>(MAXHIST) / MINHIST, r) + 0.5);
    if (i > 1 && m[i] <= m[i - 1])
      m[i] = m[i - 1] + 1;
  }
  for (int i = 1; i <= NHIST; i++)
    TB[i] = std::min(16, 10 + (i + 1) / 3);

  for (int i = 1; i <= NHIST; i++) {
    gtable[i].assign(1u << LOGG, gentry{});
    ch_i[i].init(m[i], LOGG);
    ch_t0[i].init(m[i], TB[i]);
    ch_t1[i].init(m[i], TB[i] - 1);
  }
  btable.assign(1u << LOGB, 0);
  use_alt_on_na.fill(0);

  ltable.assign(1u << LOGL, lentry{});

  Bias.assign(1u << LOGBIAS, 0);
  BiasSK.assign(1u << LOGBIAS, 0);
  BiasBank.assign(1u << LOGBIAS, 0);
  // bias the bias tables towards agreeing with the TAGE prediction (lsb of index)
  for (std::size_t j = 0; j < Bias.size(); j++) {
    int8_t v = (j & 1) ? 8 : -8;
    Bias[j] = BiasSK[j] = BiasBank[j] = v;
  }
  auto init_tabs = [](auto& tabs) {
    for (auto& t : tabs)
      t.assign(1u << LOGSC, 0);
  };
  init_tabs(GGEHL);
  init_tabs(PGEHL);
  init_tabs(LGEHL);
  init_tabs(SGEHL);
  init_tabs(TGEHL);
  init_tabs(IGEHL);
  for (auto& t : LGEHL)
    for (std::size_t j = 0; j < t.size(); j++)
      t[j] = (j & 1) ? 0 : -1;
  Pupdatethreshold.assign(1u << LOGSIZEUP, 0);
  L_shist.assign(NLOCAL, 0);
  backward.assign(NBACKWARD, 0);
}

// ===================================================================== TAGE
uint32_t my_perceptron::F(uint64_t A, int size, int bank) const
{
  constexpr uint64_t gmask = (1ULL << LOGG) - 1;
  A = hist_mask(A, size);
  uint64_t A1 = A & gmask;
  uint64_t A2 = fold_bits(A >> LOGG, LOGG);
  int r = bank % LOGG;
  if (r)
    A2 = ((A2 << r) & gmask) | (A2 >> (LOGG - r));
  A = A1 ^ A2;
  if (r)
    A = ((A << r) & gmask) | (A >> (LOGG - r));
  return static_cast<uint32_t>(A & gmask);
}

uint32_t my_perceptron::gindex(uint64_t pc, int bank) const
{
  int M = std::min(m[bank], PHISTWIDTH);
  uint64_t idx = pc ^ (pc >> (std::abs(LOGG - bank) + 1)) ^ ch_i[bank].comp ^ F(phist, M, bank);
  return static_cast<uint32_t>(fold_bits(idx, LOGG));
}

uint16_t my_perceptron::gtag(uint64_t pc, int bank) const
{
  uint64_t t = (pc ^ (pc >> 16)) ^ ch_t0[bank].comp ^ (static_cast<uint64_t>(ch_t1[bank].comp) << 1);
  return static_cast<uint16_t>(t & ((1u << TB[bank]) - 1));
}

// ===================================================================== loop
bool my_perceptron::get_loop(uint64_t pc)
{
  LHIT = -1;
  LVALID = false;
  const uint32_t sets_mask = (1u << (LOGL - 2)) - 1;
  uint32_t set = static_cast<uint32_t>((pc ^ (pc >> 2)) & sets_mask);
  uint16_t tag = static_cast<uint16_t>(((pc >> (LOGL - 2)) ^ (pc >> 2)) & ((1u << LOOPTAG) - 1));
  for (int w = 0; w < 4; w++) {
    int idx = static_cast<int>(set * 4 + w);
    auto& e = ltable[idx];
    if (e.tag == tag) {
      LHIT = w;
      LIDX = idx;
      LVALID = (e.confid == CONFLOOP) || (e.confid * e.nbiter > 128);
      if (e.curriter + 1 == e.nbiter)
        return !e.dir;
      return e.dir;
    }
  }
  return false;
}

void my_perceptron::loop_update(bool taken, bool alloc, uint64_t pc)
{
  if (LHIT >= 0) {
    auto& e = ltable[LIDX];
    if (LVALID) {
      if (taken != predloop) {
        // free the entry
        e.nbiter = 0;
        e.age = 0;
        e.confid = 0;
        e.curriter = 0;
        return;
      } else if (predloop != tage_pred || (rnd() & 7) == 0) {
        if (e.age < CONFLOOP)
          e.age++;
      }
    }
    e.curriter = (e.curriter + 1) & ((1u << LOOPWIDTH) - 1);
    if (e.curriter > e.nbiter) {
      e.confid = 0;
      e.nbiter = 0;
    }
    if (taken != e.dir) {
      if (e.curriter == e.nbiter) {
        if (e.confid < CONFLOOP)
          e.confid++;
        if (e.nbiter < 3) {
          // too short to be useful as a loop
          e.dir = taken;
          e.nbiter = 0;
          e.age = 0;
          e.confid = 0;
        }
      } else {
        if (e.nbiter == 0) {
          // first complete trip
          e.confid = 0;
          e.nbiter = e.curriter;
        } else {
          // irregular trip count
          e.nbiter = 0;
          e.confid = 0;
        }
      }
      e.curriter = 0;
    }
  } else if (alloc) {
    if ((rnd() & 3) == 0) {
      const uint32_t sets_mask = (1u << (LOGL - 2)) - 1;
      uint32_t set = static_cast<uint32_t>((pc ^ (pc >> 2)) & sets_mask);
      uint16_t tag = static_cast<uint16_t>(((pc >> (LOGL - 2)) ^ (pc >> 2)) & ((1u << LOOPTAG) - 1));
      uint32_t X = rnd() & 3;
      for (int i = 0; i < 4; i++) {
        auto& e = ltable[set * 4 + ((X + i) & 3)];
        if (e.age == 0) {
          e.dir = !taken;
          e.tag = tag;
          e.nbiter = 0;
          e.age = 7;
          e.confid = 0;
          e.curriter = 0;
          break;
        } else {
          e.age--;
        }
      }
    }
  }
}

// ======================================================================= SC
template <std::size_t N>
int my_perceptron::gehl_predict(const std::array<std::vector<int8_t>, N>& tabs, const std::array<int, N>& len, uint64_t hist, uint64_t pcx,
                                std::array<uint32_t, N>& idx) const
{
  int sum = 0;
  for (std::size_t i = 0; i < N; i++) {
    uint64_t h = hist_mask(hist, len[i]);
    uint64_t x = pcx ^ (pcx >> (LOGSC - 1)) ^ fold_bits(h, LOGSC) ^ (fold_bits(h, LOGSC - 3 - static_cast<int>(i)) << 3);
    idx[i] = static_cast<uint32_t>(x & ((1u << LOGSC) - 1));
    sum += 2 * tabs[i][idx[i]] + 1;
  }
  return sum;
}

template <std::size_t N>
void my_perceptron::gehl_update(std::array<std::vector<int8_t>, N>& tabs, const std::array<uint32_t, N>& idx, bool taken)
{
  for (std::size_t i = 0; i < N; i++)
    ctrupdate(tabs[i][idx[i]], taken, PERCWIDTH);
}

// ================================================================ predict
void my_perceptron::predict_conditional(uint64_t pc)
{
  have_pred = true;
  pred_pc = pc;

  // ---------------- TAGE
  for (int i = 1; i <= NHIST; i++) {
    GI[i] = gindex(pc, i);
    GTAG[i] = gtag(pc, i);
  }
  BI = static_cast<uint32_t>((pc ^ (pc >> 2) ^ (pc >> LOGB)) & ((1u << LOGB) - 1));

  HitBank = AltBank = 0;
  for (int i = NHIST; i > 0; i--) {
    if (gtable[i][GI[i]].tag == GTAG[i]) {
      HitBank = i;
      break;
    }
  }
  for (int i = HitBank - 1; i > 0; i--) {
    if (gtable[i][GI[i]].tag == GTAG[i]) {
      AltBank = i;
      break;
    }
  }

  int8_t bctr = btable[BI];
  bool bimpred = bctr >= 0;
  if (HitBank > 0) {
    int ctr = gtable[HitBank][GI[HitBank]].ctr;
    LongestMatchPred = ctr >= 0;
    alttaken = AltBank > 0 ? (gtable[AltBank][GI[AltBank]].ctr >= 0) : bimpred;
    int a = std::abs(2 * ctr + 1);
    HighConf = a >= (1 << CWIDTH) - 1;
    MedConf = a == 5;
    LowConf = a == 1;
    bool use_alt = LowConf && use_alt_on_na[pc & ((1u << LOGUSEALT) - 1)] >= 0;
    tage_pred = use_alt ? alttaken : LongestMatchPred;
  } else {
    LongestMatchPred = alttaken = tage_pred = bimpred;
    HighConf = (bctr == -2 || bctr == 1);
    MedConf = false;
    LowConf = !HighConf;
  }

  // ---------------- loop
  predloop = get_loop(pc);
  pred_inter = (LVALID && WITHLOOP >= 0) ? predloop : tage_pred;

  // ---------------- statistical corrector
  const uint32_t bmask = (1u << LOGBIAS) - 1;
  uint64_t pch = pc ^ (pc >> 2);
  IndBias = static_cast<uint32_t>((((pch << 1) ^ static_cast<uint64_t>(LowConf & (LongestMatchPred != alttaken))) << 1) + pred_inter) & bmask;
  IndBiasSK = static_cast<uint32_t>(((((pc ^ (pc >> (LOGBIAS - 2))) << 1) ^ static_cast<uint64_t>(HighConf)) << 1) + pred_inter) & bmask;
  IndBiasBank = static_cast<uint32_t>(pred_inter + (((HitBank + 1) / 4) << 4) + (HighConf << 1) + (LowConf << 2) + ((AltBank != 0) << 3)
                                      + ((pch) << 7))
                & bmask;

  LSUM = 0;
  LSUM += 2 * Bias[IndBias] + 1;
  LSUM += 2 * BiasSK[IndBiasSK] + 1;
  LSUM += 2 * BiasBank[IndBiasBank] + 1;

  uint64_t pcx = (pc << 1) + pred_inter;
  LSUM += gehl_predict(GGEHL, Gm, GHIST, pcx, idxG);
  LSUM += gehl_predict(PGEHL, Pm, phist, pcx, idxP);
  LSUM += gehl_predict(LGEHL, Lm, L_shist[pch & (NLOCAL - 1)], pcx, idxL);
  LSUM += gehl_predict(SGEHL, Sm, S_slhist[(pc ^ (pc >> 5)) & (NSECLOCAL - 1)], pcx, idxS);
  LSUM += gehl_predict(TGEHL, Tm, T_slhist[(pc ^ (pc >> 3) ^ (pc >> 6)) & (NTLOCAL - 1)], pcx, idxT);
  LSUM += gehl_predict(IGEHL, Im, IMLIcount, pcx, idxI);

  IndUpd = static_cast<uint32_t>(pch & ((1u << LOGSIZEUP) - 1));
  THRES = (updatethreshold >> 3) + Pupdatethreshold[IndUpd];

  SCPRED = LSUM >= 0;
  final_pred = pred_inter;
  if (pred_inter != SCPRED) {
    final_pred = SCPRED;
    int al = std::abs(LSUM);
    if (HighConf) {
      if (al < THRES / 4)
        final_pred = pred_inter;
      else if (al < THRES / 2)
        final_pred = (SecondH < 0) ? SCPRED : pred_inter;
    }
    if (MedConf) {
      if (al < THRES / 4)
        final_pred = (FirstH < 0) ? SCPRED : pred_inter;
    }
  }
}

bool my_perceptron::predict_branch(champsim::address ip, champsim::address, bool, uint8_t branch_type)
{
  if (branch_type == BRANCH_CONDITIONAL || branch_type == BRANCH_OTHER) {
    predict_conditional(ip.to<uint64_t>());
    return final_pred;
  }
  if (branch_type == NOT_BRANCH)
    return false;
  return true; // unconditional branches are always taken
}

// ================================================================== update
void my_perceptron::sc_update(bool taken)
{
  int al = std::abs(LSUM);
  if (pred_inter != SCPRED) {
    if (al < THRES && HighConf && al < THRES / 2 && al >= THRES / 4)
      ctrupdate(SecondH, pred_inter == taken, CONFWIDTH);
    if (MedConf && al < THRES / 4)
      ctrupdate(FirstH, pred_inter == taken, CONFWIDTH);
  }

  if (SCPRED != taken || al < THRES) {
    if (SCPRED != taken) {
      if (Pupdatethreshold[IndUpd] < (1 << (WIDTHRESP - 1)) - 1)
        Pupdatethreshold[IndUpd]++;
      if (updatethreshold < (1 << WIDTHRES) - 1)
        updatethreshold++;
    } else {
      if (Pupdatethreshold[IndUpd] > -(1 << (WIDTHRESP - 1)))
        Pupdatethreshold[IndUpd]--;
      if (updatethreshold > 0)
        updatethreshold--;
    }
    ctrupdate(Bias[IndBias], taken, PERCWIDTH);
    ctrupdate(BiasSK[IndBiasSK], taken, PERCWIDTH);
    ctrupdate(BiasBank[IndBiasBank], taken, PERCWIDTH);
    gehl_update(GGEHL, idxG, taken);
    gehl_update(PGEHL, idxP, taken);
    gehl_update(LGEHL, idxL, taken);
    gehl_update(SGEHL, idxS, taken);
    gehl_update(TGEHL, idxT, taken);
    gehl_update(IGEHL, idxI, taken);
  }
}

void my_perceptron::tage_update(bool taken)
{
  bool ALLOC = (tage_pred != taken) && (HitBank < NHIST);

  if (HitBank > 0 && LowConf) {
    if (LongestMatchPred == taken)
      ALLOC = false;
    if (LongestMatchPred != alttaken)
      ctrupdate(use_alt_on_na[pred_pc & ((1u << LOGUSEALT) - 1)], alttaken == taken, ALTWIDTH);
  }

  if (ALLOC) {
    int maxalloc = ((rnd() & 127) < 32) ? 2 : 1;
    int start = HitBank + 1;
    if ((rnd() & 1) && start < NHIST)
      start++;
    int NA = 0, penalty = 0;
    for (int i = start; i <= NHIST; i++) {
      auto& e = gtable[i][GI[i]];
      if (e.u == 0) {
        e.tag = GTAG[i];
        e.ctr = taken ? 0 : -1;
        e.u = 0;
        NA++;
        if (NA >= maxalloc)
          break;
        i++; // spread the allocations
      } else {
        penalty++;
      }
    }
    if (NA == 0 && start > HitBank + 1) {
      // try the skipped bank
      auto& e = gtable[HitBank + 1][GI[HitBank + 1]];
      if (e.u == 0) {
        e.tag = GTAG[HitBank + 1];
        e.ctr = taken ? 0 : -1;
        NA++;
      }
    }
    TICK += penalty - 2 * NA;
    if (TICK < 0)
      TICK = 0;
    if (TICK >= BORNTICK) {
      for (int i = 1; i <= NHIST; i++)
        for (auto& e : gtable[i])
          e.u >>= 1;
      TICK = 0;
    }
  }

  auto baseupdate = [&](bool t) { ctrupdate(btable[BI], t, 2); };

  if (HitBank > 0) {
    auto& e = gtable[HitBank][GI[HitBank]];
    if (e.u == 0) {
      if (AltBank > 0)
        ctrupdate(gtable[AltBank][GI[AltBank]].ctr, taken, CWIDTH);
      else
        baseupdate(taken);
    }
    ctrupdate(e.ctr, taken, CWIDTH);
    if (LongestMatchPred != alttaken) {
      if (LongestMatchPred == taken) {
        if (e.u < UMAX)
          e.u++;
      } else if (e.u > 0) {
        e.u--;
      }
    }
  } else {
    baseupdate(taken);
  }
}

void my_perceptron::history_update(uint64_t pc, uint64_t target, bool taken, uint8_t branch_type)
{
  bool cond = (branch_type == BRANCH_CONDITIONAL || branch_type == BRANCH_OTHER);
  if (cond) {
    uint64_t pch = pc ^ (pc >> 2);
    GHIST = (GHIST << 1) | static_cast<uint64_t>(taken);
    auto& L = L_shist[pch & (NLOCAL - 1)];
    L = (L << 1) | static_cast<uint64_t>(taken);
    auto& S = S_slhist[(pc ^ (pc >> 5)) & (NSECLOCAL - 1)];
    S = ((S << 1) | static_cast<uint64_t>(taken)) ^ (pc & 15);
    auto& T = T_slhist[(pc ^ (pc >> 3) ^ (pc >> 6)) & (NTLOCAL - 1)];
    T = (T << 1) | static_cast<uint64_t>(taken);
    // not-taken branches report target 0: remember the direction of each branch
    auto& bw = backward[pch & (NBACKWARD - 1)];
    if (taken)
      bw = target < pc;
    if (bw) { // backward branch : inner-most loop iteration counter
      if (taken) {
        if (IMLIcount < 1023)
          IMLIcount++;
      } else {
        IMLIcount = 0;
      }
    }
  }

  int maxt = 2;
  if (branch_type == BRANCH_INDIRECT || branch_type == BRANCH_INDIRECT_CALL || branch_type == BRANCH_RETURN)
    maxt = 3;
  uint64_t T = (pc ^ (pc >> 2)) ^ static_cast<uint64_t>(taken);
  uint64_t PATH = pc ^ (pc >> 2) ^ (pc >> 4);
  if (!cond && taken) {
    T ^= target >> 2;
    PATH ^= (target >> 2) ^ (target >> 4);
  }
  for (int t = 0; t < maxt; t++) {
    uint8_t DIR = T & 1;
    T >>= 1;
    uint64_t PATHBIT = PATH & 127;
    PATH >>= 1;
    ptghist--;
    ghist[ptghist & (HISTBUFLEN - 1)] = DIR;
    phist = ((phist << 1) ^ PATHBIT) & ((1ULL << PHISTWIDTH) - 1);
    for (int i = 1; i <= NHIST; i++) {
      ch_i[i].update(ghist.data(), ptghist);
      ch_t0[i].update(ghist.data(), ptghist);
      ch_t1[i].update(ghist.data(), ptghist);
    }
  }
}

void my_perceptron::last_branch_result(champsim::address ip, champsim::address branch_target, bool taken, uint8_t branch_type)
{
  uint64_t pc = ip.to<uint64_t>();
  uint64_t target = branch_target.to<uint64_t>();

  if (branch_type == BRANCH_CONDITIONAL || branch_type == BRANCH_OTHER) {
    if (!have_pred || pred_pc != pc)
      predict_conditional(pc);

    sc_update(taken);

    if (LVALID && predloop != tage_pred)
      ctrupdate(WITHLOOP, predloop == taken, 7);
    loop_update(taken, tage_pred != taken, pc);

    tage_update(taken);
  }

  history_update(pc, target, taken, branch_type);
  have_pred = false;
}
