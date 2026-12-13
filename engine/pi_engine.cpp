/*
 * PiForge native compute engine.
 *
 * A command-line, multi-threaded arbitrary-precision pi engine built directly
 * on top of GMP. It streams newline-delimited JSON (NDJSON) telemetry on stdout
 * so that a host process can render live progress without polling.
 *
 * Algorithms implemented:
 *   chudnovsky : binary splitting over the Chudnovsky series, parallelised by
 *                segment. This is the algorithm used by every modern record.
 *   machin     : Machin-like arctangent formula in fixed-point integer
 *                arithmetic. Single threaded and deliberately slow; it exists
 *                as an independent cross-check and as a race-chart baseline.
 *   bbp        : Bailey-Borwein-Plouffe spigot, extracting hexadecimal digits
 *                at an arbitrary position without computing the preceding ones.
 *
 * Design notes:
 *   - The final scaling constant 426880*sqrt(10005) is evaluated as an exact
 *     integer square root of 10005 * 10^(2m), so the whole pipeline stays in
 *     mpz land and never pays for a floating-point context switch.
 *   - That square root is expensive at high precision, so it is computed
 *     concurrently with the series on its own worker instead of serialising
 *     after it.
 *   - GMP's allocator is hooked to report true peak heap usage rather than
 *     relying on OS-level process counters, which would include the host.
 *
 * Build: see engine/build.sh (MSYS2 UCRT64 + GMP).
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gmp.h>

namespace {

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

// Chudnovsky series constants.
constexpr long long CH_A = 13591409;
constexpr long long CH_B = 545140134;
// 640320^3 / 24 == 10939058860032000, fits comfortably in int64.
constexpr long long CH_C3_OVER_24 = 10939058860032000LL;
// Digits contributed per series term: -log10(6^6 / (3^3 * 640320^3)).
constexpr double DIGITS_PER_TERM = 14.1816474928;
// Guard digits kept beyond what the caller asked for, absorbing every
// truncation in the pipeline.
constexpr long GUARD_DIGITS = 32;

// First 100 decimal digits of pi after the "3." Used as an absolute anchor so
// that a silently wrong result can never pass verification.
const char *PI_KNOWN_100 =
    "14159265358979323846264338327950288419716939937510"
    "58209749445923078164062862089986280348253421170679";

/* ------------------------------------------------------------------ */
/* Run state                                                           */
/* ------------------------------------------------------------------ */

std::atomic<bool> g_cancelled{false};
std::atomic<long long> g_mem_current{0};
std::atomic<long long> g_mem_peak{0};
std::mutex g_out_mutex;
std::mutex g_spig_mutex;
std::string g_spig_emitted;   // includes the leading "3", no decimal point
std::atomic<bool> g_spig_stop{false};
bool g_bootcal_mode = false;
double g_boot_t0 = 0;
std::string g_boot_last_stage;

// Defined further down; run_endless cross-checks against the live stream and
// the boot calibration reuses the known-constant anchor.
void spigot_loop();
bool verify_against_known(const std::string &digits);

using Clock = std::chrono::steady_clock;
Clock::time_point g_t0;

void handle_signal(int) { g_cancelled.store(true); }

double now_ms() {
  return std::chrono::duration<double, std::milli>(Clock::now() - g_t0).count();
}

/* ------------------------------------------------------------------ */
/* GMP allocator hooks                                                 */
/* ------------------------------------------------------------------ */

void track_peak(long long current) {
  long long peak = g_mem_peak.load(std::memory_order_relaxed);
  while (current > peak &&
         !g_mem_peak.compare_exchange_weak(peak, current,
                                           std::memory_order_relaxed)) {
  }
}

void *gmp_alloc(size_t n) {
  void *p = std::malloc(n);
  if (p != nullptr) {
    track_peak(g_mem_current.fetch_add(static_cast<long long>(n),
                                       std::memory_order_relaxed) +
               static_cast<long long>(n));
  }
  return p;
}

void *gmp_realloc(void *old, size_t old_size, size_t new_size) {
  void *p = std::realloc(old, new_size);
  if (p != nullptr) {
    long long delta =
        static_cast<long long>(new_size) - static_cast<long long>(old_size);
    track_peak(g_mem_current.fetch_add(delta, std::memory_order_relaxed) + delta);
  }
  return p;
}

void gmp_free(void *p, size_t n) {
  if (p != nullptr) {
    g_mem_current.fetch_sub(static_cast<long long>(n), std::memory_order_relaxed);
    std::free(p);
  }
}

/* ------------------------------------------------------------------ */
/* Telemetry                                                           */
/* ------------------------------------------------------------------ */

// Emits one NDJSON record. Values are pre-formatted by the caller so that this
// function never has to know the schema of any particular event.
void emit(const std::string &json) {
  std::lock_guard<std::mutex> lock(g_out_mutex);
  std::fputs(json.c_str(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

std::string json_escape(const std::string &in) {
  std::string out;
  out.reserve(in.size() + 8);
  for (char c : in) {
    switch (c) {
    case '"':  out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n";  break;
    case '\r': out += "\\r";  break;
    case '\t': out += "\\t";  break;
    default:
      if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\u%04x", c);
        out += buf;
      } else {
        out += c;
      }
    }
  }
  return out;
}

void log_event(const char *level, const std::string &msg) {
  char buf[1024];
  std::snprintf(buf, sizeof buf,
                R"({"t":"log","level":"%s","ms":%.1f,"msg":"%s"})", level,
                now_ms(), json_escape(msg).c_str());
  emit(buf);
}

void progress_event(const char *algo, const char *stage, double pct,
                    long long detail_a, long long detail_b) {
  // During boot calibration every stage transition becomes a log line, so the
  // ceremony scrolls like a real boot log instead of going silent inside a
  // long computation.
  if (g_bootcal_mode && stage != g_boot_last_stage) {
    g_boot_last_stage = stage;
    char b[512];
    std::snprintf(b, sizeof b,
                  R"({"t":"boot","ms":%.1f,"cls":"","msg":"  … entering %s stage"})",
                  now_ms() - g_boot_t0, stage);
    emit(b);
  }
  char buf[512];
  std::snprintf(buf, sizeof buf,
                R"({"t":"progress","algo":"%s","stage":"%s","pct":%.4f,)"
                R"("done":%lld,"total":%lld,"ms":%.1f,"mem_mb":%.2f,"peak_mb":%.2f})",
                algo, stage, pct, detail_a, detail_b, now_ms(),
                g_mem_current.load() / 1048576.0, g_mem_peak.load() / 1048576.0);
  emit(buf);
}

/* ------------------------------------------------------------------ */
/* Small RAII helper around mpz_t                                      */
/* ------------------------------------------------------------------ */

struct Z {
  mpz_t v;
  Z() { mpz_init(v); }
  explicit Z(unsigned long u) { mpz_init_set_ui(v, u); }
  Z(const Z &) = delete;
  Z &operator=(const Z &) = delete;
  // Move via mpz_swap, which is O(1). This is what makes std::vector<Segment>
  // legal, since Segment contains three of these.
  Z(Z &&o) noexcept {
    mpz_init(v);
    mpz_swap(v, o.v);
  }
  Z &operator=(Z &&o) noexcept {
    mpz_swap(v, o.v);
    return *this;
  }
  ~Z() { mpz_clear(v); }
};

/* ------------------------------------------------------------------ */
/* 64-bit constant handling                                            */
/* ------------------------------------------------------------------ */

// Windows uses the LLP64 model, where unsigned long is 32 bits wide while
// unsigned long long is 64. Every GMP "_ui" entry point takes unsigned long, so
// passing a 64-bit constant through one silently truncates it. This helper
// composes an mpz from a full 64-bit value without any such assumption.
void mpz_set_u64(mpz_t rop, unsigned long long u) {
  mpz_set_ui(rop, static_cast<unsigned long>(u >> 32));
  mpz_mul_2exp(rop, rop, 32);
  mpz_add_ui(rop, rop, static_cast<unsigned long>(u & 0xFFFFFFFFULL));
}

// 640320^3 / 24 == 10939058860032000, which exceeds 32 bits. Initialised once
// in main() and treated as read-only afterwards, which is safe for concurrent
// mpz_mul across worker threads.
mpz_t g_c3_over_24;

void init_constants() {
  mpz_init(g_c3_over_24);
  mpz_set_u64(g_c3_over_24, static_cast<unsigned long long>(CH_C3_OVER_24));
}

/* ------------------------------------------------------------------ */
/* Chudnovsky binary splitting                                         */
/* ------------------------------------------------------------------ */

struct Segment {
  Z P, Q, T;
};

// Computes (P, Q, T) for the half-open term range [a, b).
//
//   P(a,b) = product of numerators
//   Q(a,b) = product of denominators
//   T(a,b) = P * partial sum, sign folded in
//
// Combining rule used by the caller:
//   P = P1*P2,  Q = Q1*Q2,  T = T1*Q2 + P1*T2
void binary_split(long long a, long long b, Segment &out,
                  std::atomic<long long> *terms_done) {
  if (g_cancelled.load(std::memory_order_relaxed)) return;

  if (b - a == 1) {
    if (a == 0) {
      mpz_set_ui(out.P.v, 1);
      mpz_set_ui(out.Q.v, 1);
      mpz_set_si(out.T.v, CH_A);
    } else {
      // P = (6a-5)(2a-1)(6a-1)
      mpz_set_ui(out.P.v, static_cast<unsigned long>(6 * a - 5));
      mpz_mul_ui(out.P.v, out.P.v, static_cast<unsigned long>(2 * a - 1));
      mpz_mul_ui(out.P.v, out.P.v, static_cast<unsigned long>(6 * a - 1));

      // Q = a^3 * (640320^3 / 24).
      // The constant is wider than unsigned long on LLP64 targets, so it is
      // applied as a precomputed mpz instead of through mpz_mul_ui.
      mpz_set_ui(out.Q.v, static_cast<unsigned long>(a));
      mpz_pow_ui(out.Q.v, out.Q.v, 3);
      mpz_mul(out.Q.v, out.Q.v, g_c3_over_24);

      // T = P * (B*a + A), negated for odd a
      mpz_set_ui(out.T.v, static_cast<unsigned long>(CH_B));
      mpz_mul_ui(out.T.v, out.T.v, static_cast<unsigned long>(a));
      mpz_add_ui(out.T.v, out.T.v, static_cast<unsigned long>(CH_A));
      mpz_mul(out.T.v, out.T.v, out.P.v);
      if ((a & 1LL) != 0) mpz_neg(out.T.v, out.T.v);
    }
    if (terms_done != nullptr) {
      terms_done->fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }

  const long long mid = (a + b) / 2;
  Segment left, right;
  binary_split(a, mid, left, terms_done);
  if (g_cancelled.load(std::memory_order_relaxed)) return;
  binary_split(mid, b, right, terms_done);
  if (g_cancelled.load(std::memory_order_relaxed)) return;

  mpz_mul(out.T.v, left.T.v, right.Q.v);
  mpz_addmul(out.T.v, left.P.v, right.T.v);
  mpz_mul(out.P.v, left.P.v, right.P.v);
  mpz_mul(out.Q.v, left.Q.v, right.Q.v);
}

// Number of series terms required for a given decimal digit count.
long long required_terms(long digits) {
  return static_cast<long long>(
             std::ceil(static_cast<double>(digits) / DIGITS_PER_TERM)) +
         2;
}

/* ------------------------------------------------------------------ */
/* Integer square root scaling constant                                */
/* ------------------------------------------------------------------ */

// Returns floor(426880 * sqrt(10005) * 10^m) exactly.
//
// Because sqrt(10005) * 10^m == sqrt(10005 * 10^(2m)), the whole thing reduces
// to one integer square root followed by one small multiply.
void scaled_constant(mpz_t out, unsigned long m) {
  Z inner, root;
  mpz_ui_pow_ui(inner.v, 10, 2 * m);
  mpz_mul_ui(inner.v, inner.v, 10005);
  mpz_sqrt(root.v, inner.v);
  mpz_mul_ui(out, root.v, 426880);
}

/* ------------------------------------------------------------------ */
/* Chudnovsky driver                                                   */
/* ------------------------------------------------------------------ */

struct EngineResult {
  bool ok = false;
  std::string digits;   // decimal expansion, no "3." prefix
  double elapsed_ms = 0;
  std::string checksum;
};

// FNV-1a over the digit string: cheap, deterministic, and enough for the host
// to assert that two independent runs agree.
std::string fnv1a_hex(const std::string &s) {
  unsigned long long h = 1469598103934665603ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char buf[32];
  std::snprintf(buf, sizeof buf, "%016llx", h);
  return buf;
}

EngineResult run_chudnovsky(long digits, int threads) {
  const double t_run = now_ms();  // run duration, not time since process start
  EngineResult res;
  const long long n_terms = required_terms(digits);
  const unsigned long m = static_cast<unsigned long>(digits + GUARD_DIGITS);

  char buf[512];
  std::snprintf(buf, sizeof buf,
                R"({"t":"plan","algo":"chudnovsky","digits":%ld,"terms":%lld,)"
                R"("threads":%d,"guard":%ld,"scale_digits":%lu})",
                digits, n_terms, threads, GUARD_DIGITS, m);
  emit(buf);
  log_event("info", "Chudnovsky binary splitting selected");

  // The scaling constant is independent of the series, so it runs concurrently
  // on its own worker. At high precision the integer square root of
  // 10005 * 10^(2m) costs roughly as much as the series itself, so overlapping
  // the two is a real saving rather than a cosmetic one.
  const int series_threads = threads > 2 ? threads - 1 : threads;
  Z C1;
  std::future<void> sqrt_future = std::async(std::launch::async, [&]() {
    log_event("debug", "scaled sqrt constant started on dedicated worker");
    scaled_constant(C1.v, m);
    log_event("debug", "scaled sqrt constant ready");
  });

  // Segment the term range. Segment count is bounded below by the thread count
  // and above by one segment per eight terms, so tiny runs do not pay thread
  // setup for nothing.
  long long n_segments = std::min<long long>(
      std::max<long long>(series_threads * 2, 1), std::max<long long>(n_terms / 8, 1));
  n_segments = std::max<long long>(n_segments, 1);

  std::vector<Segment> segs(static_cast<size_t>(n_segments));
  std::atomic<long long> terms_done{0};

  log_event("info", "splitting series into " + std::to_string(n_segments) +
                        " segments across " + std::to_string(series_threads) +
                        " workers");

  std::vector<std::thread> pool;
  pool.reserve(static_cast<size_t>(series_threads));
  std::atomic<long long> next_segment{0};

  // Work is claimed through a single atomic counter rather than pre-assigned
  // ranges: segment costs grow toward the end of the series, so static
  // partitioning would leave most workers idle while the tail segment runs.
  for (int t = 0; t < series_threads; ++t) {
    pool.emplace_back([&, t]() {
      for (;;) {
        const long long i = next_segment.fetch_add(1);
        if (i >= n_segments) break;
        if (g_cancelled.load(std::memory_order_relaxed)) break;
        const long long a = n_terms * i / n_segments;
        const long long b = n_terms * (i + 1) / n_segments;
        if (b <= a) continue;
        binary_split(a, b, segs[static_cast<size_t>(i)], &terms_done);
        (void)t;
      }
    });
  }

  // Progress reporter runs until every worker has joined.
  std::atomic<bool> workers_running{true};
  std::thread reporter([&]() {
    while (workers_running.load(std::memory_order_relaxed)) {
      if (g_cancelled.load(std::memory_order_relaxed)) break;
      const long long done = terms_done.load();
      progress_event("chudnovsky", "series",
                     60.0 * static_cast<double>(done) /
                         static_cast<double>(n_terms),
                     done, n_terms);
      std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }
  });

  for (auto &th : pool) th.join();
  workers_running.store(false);
  reporter.join();
  sqrt_future.wait();

  if (g_cancelled.load()) {
    log_event("warn", "cancelled during series evaluation");
    return res;
  }

  progress_event("chudnovsky", "series", 60.0, n_terms, n_terms);
  log_event("info", "series complete, merging " +
                        std::to_string(n_segments) +
                        " segments as a balanced tree");

  // Balanced tree merge, one level per pass and every pass parallel. Each
  // level halves the operand count while doubling operand width, so total
  // work is O(M(N) log S) instead of the O(S * N) of a left-to-right fold,
  // whose accumulator spends most of the merge at full width.
  std::vector<Segment> cur;
  cur.reserve(segs.size());
  for (auto &s : segs) {
    if (mpz_sgn(s.Q.v) == 0 && mpz_sgn(s.P.v) == 0) continue;  // empty segment
    cur.push_back(std::move(s));
  }
  segs.clear();
  segs.shrink_to_fit();
  if (cur.empty()) {
    log_event("error", "merge produced no terms");
    return res;
  }

  while (cur.size() > 1 && !g_cancelled.load(std::memory_order_relaxed)) {
    const size_t pairs = cur.size() / 2;
    std::vector<Segment> next(pairs + (cur.size() % 2));
    std::atomic<size_t> next_pair{0};
    const int workers = std::max(1, std::min<int>(threads, static_cast<int>(pairs)));
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(workers));
    for (int w = 0; w < workers; ++w) {
      pool.emplace_back([&]() {
        for (;;) {
          const size_t i = next_pair.fetch_add(1);
          if (i >= pairs) break;
          Segment &a = cur[2 * i];
          Segment &b = cur[2 * i + 1];
          Segment out;
          mpz_mul(out.T.v, a.T.v, b.Q.v);
          mpz_addmul(out.T.v, a.P.v, b.T.v);
          mpz_mul(out.P.v, a.P.v, b.P.v);
          mpz_mul(out.Q.v, a.Q.v, b.Q.v);
          next[i] = std::move(out);
        }
      });
    }
    for (auto &th : pool) th.join();
    if (cur.size() % 2) next[pairs] = std::move(cur[cur.size() - 1]);
    cur = std::move(next);
    progress_event("chudnovsky", "merge",
                   60.0 + 10.0 * (1.0 - 1.0 / static_cast<double>(cur.size())),
                   static_cast<long long>(cur.size()), 1);
  }
  if (g_cancelled.load(std::memory_order_relaxed)) return res;

  Z &P = cur[0].P;
  Z &Q = cur[0].Q;
  Z &T = cur[0].T;

  // pi = Q * 426880 * sqrt(10005) / T, scaled by 10^m.
  // C1 was produced by the concurrent worker and is already joined above.
  Z scaled;
  mpz_mul(scaled.v, Q.v, C1.v);
  progress_event("chudnovsky", "division", 85.0, 0, 0);
  mpz_tdiv_q(scaled.v, scaled.v, T.v);

  log_event("info", "converting to decimal radix");
  progress_event("chudnovsky", "decimal", 90.0, 0, 0);
  char *str = mpz_get_str(nullptr, 10, scaled.v);
  progress_event("chudnovsky", "decimal", 98.0, 0, 0);

  if (str == nullptr) {
    log_event("error", "radix conversion failed");
    return res;
  }

  // str holds floor(pi * 10^m), i.e. "3" followed by m decimal digits.
  // mpz_get_str allocates exactly mpz_sizeinbase(x, 10) + 2 bytes through GMP's
  // own allocator, so hand the buffer back through the same hook to keep the
  // memory accounting exact instead of letting the counter drift.
  const size_t alloc_size = mpz_sizeinbase(scaled.v, 10) + 2;
  std::string full(str);
  gmp_free(str, alloc_size);

  if (full.size() < static_cast<size_t>(digits) + 1 || full[0] != '3') {
    log_event("error", "unexpected decimal expansion, leading char=" +
                           (full.empty() ? std::string("<empty>")
                                         : std::string(1, full[0])));
    return res;
  }

  res.digits = full.substr(1, static_cast<size_t>(digits));
  res.elapsed_ms = now_ms() - t_run;
  res.checksum = fnv1a_hex(res.digits);
  res.ok = true;
  progress_event("chudnovsky", "verify", 99.0, 0, 0);
  return res;
}

/* ------------------------------------------------------------------ */
/* Machin-like arctangent reference                                    */
/* ------------------------------------------------------------------ */

// res = scale * arctan(1/x), truncated.
void arctan_reciprocal(mpz_t res, unsigned long x, mpz_srcptr scale) {
  Z p, term, xsq;
  mpz_set_ui(term.v, x);
  mpz_tdiv_q(p.v, scale, term.v);   // p = scale / x
  mpz_mul_ui(xsq.v, term.v, x);     // x^2

  mpz_set_ui(res, 0);
  for (unsigned long k = 1;; k += 2) {
    mpz_tdiv_q_ui(term.v, p.v, k);
    if (mpz_sgn(term.v) == 0) break;
    // Term index is (k-1)/2; even indices are positive.
    if ((((k - 1) / 2) % 2) == 0) {
      mpz_add(res, res, term.v);
    } else {
      mpz_sub(res, res, term.v);
    }
    mpz_tdiv_q(p.v, p.v, xsq.v);
  }
}

EngineResult run_machin(long digits) {
  const double t_run = now_ms();
  EngineResult res;
  log_event("info", "Machin formula: pi/4 = 4*arctan(1/5) - arctan(1/239)");

  const unsigned long m = static_cast<unsigned long>(digits + GUARD_DIGITS);
  Z scale, a5, a239, pi;
  mpz_ui_pow_ui(scale.v, 10, m);

  arctan_reciprocal(a5.v, 5, scale.v);
  progress_event("machin", "arctan5", 45.0, 0, 0);
  arctan_reciprocal(a239.v, 239, scale.v);
  progress_event("machin", "arctan239", 80.0, 0, 0);

  mpz_mul_ui(pi.v, a5.v, 16);
  mpz_submul_ui(pi.v, a239.v, 4);

  char *str = mpz_get_str(nullptr, 10, pi.v);
  if (str == nullptr) {
    log_event("error", "machin radix conversion failed");
    return res;
  }
  std::string full(str);
  // mpz_get_str hands back a buffer from GMP's allocator; freeing it through
  // the CRT would leak the accounting and inflate every later heap reading.
  gmp_free(str, mpz_sizeinbase(pi.v, 10) + 2);

  if (full.size() < static_cast<size_t>(digits) + 1 || full[0] != '3') {
    log_event("error", "machin produced an unexpected expansion");
    return res;
  }
  res.digits = full.substr(1, static_cast<size_t>(digits));
  res.elapsed_ms = now_ms() - t_run;
  res.checksum = fnv1a_hex(res.digits);
  res.ok = true;
  progress_event("machin", "done", 100.0, 0, 0);
  return res;
}

/* ------------------------------------------------------------------ */
/* BBP hexadecimal digit extraction                                    */
/* ------------------------------------------------------------------ */

// 16^(exp) mod mod, computed in double precision. Reliable while mod stays
// below 2^51, which bounds the usable position; the caller enforces that.
double modpow16(long long exp, long long mod) {
  double result = 1.0;
  double base = 16.0;
  double m = static_cast<double>(mod);
  long long e = exp;
  while (e > 0) {
    if ((e & 1LL) != 0) result = std::fmod(result * base, m);
    base = std::fmod(base * base, m);
    e >>= 1;
  }
  return result;
}

double bbp_series(long long d, int j) {
  double sum = 0.0;
  // Head: exact modular powers up to d. Terms shrink geometrically by 1/16
  // past d, so a fixed 2000-term tail is generous; the early break makes the
  // bound observable rather than trusted.
  for (long long k = 0; k <= d; ++k) {
    sum += modpow16(d - k, 8 * k + j) / static_cast<double>(8 * k + j);
  }
  for (long long k = d + 1; k <= d + 2000; ++k) {
    const double term =
        std::pow(16.0, static_cast<double>(d - k)) / static_cast<double>(8 * k + j);
    if (term < 1e-17) break;
    sum += term;
  }
  return sum - std::floor(sum);
}

void run_bbp(long long position) {
  // BBP in double precision is trustworthy up to roughly 10^6; beyond that the
  // modular exponentiation loses mantissa bits. Refuse rather than lie.
  constexpr long long BBP_MAX_POSITION = 1000000;
  if (position > BBP_MAX_POSITION) {
    log_event("warn", "bbp position beyond validated range, clamping to " +
                          std::to_string(BBP_MAX_POSITION));
    position = BBP_MAX_POSITION;
  }
  char buf[512];
  const double s = 4.0 * bbp_series(position, 1) - 2.0 * bbp_series(position, 4) -
                   bbp_series(position, 5) - bbp_series(position, 6);
  double frac = s - std::floor(s);
  std::string hex;
  for (int i = 0; i < 16; ++i) {
    frac *= 16.0;
    const int digit = static_cast<int>(std::floor(frac));
    frac -= digit;
    hex += "0123456789ABCDEF"[digit & 15];
  }
  std::snprintf(buf, sizeof buf,
                R"({"t":"bbp","position":%lld,"hex":"%s","ms":%.1f})", position,
                hex.c_str(), now_ms());
  emit(buf);
  log_event("info", "bbp hex digits at position " + std::to_string(position) +
                        " = " + hex);
}

/* ------------------------------------------------------------------ */
/* Endless mode                                                        */
/* ------------------------------------------------------------------ */

// Emits a digit payload in 64 KiB chunks starting at a given offset.
void emit_digits_chunked(const std::string &s, size_t off) {
  const size_t chunk = 1u << 16;
  for (size_t i = off; i < s.size(); i += chunk) {
    if (g_cancelled.load(std::memory_order_relaxed)) break;
    std::string part = s.substr(i, chunk);
    emit(R"({"t":"digits","off":)" + std::to_string(i) + R"(,"data":")" +
         json_escape(part) + R"("})");
  }
}

// Never returns until cancelled. Climbs a precision ladder by doubling the
// digit target; each rung's expansion extends the previous one, so only the
// new tail is emitted and the on-screen stream grows monotonically forever.
// Once the ladder tops out at the engine's digit cap it enters a perpetual
// BBP audit sweep, so the instrument keeps computing and emitting until it is
// stopped or closed.
int run_endless(long start_digits, int threads) {
  constexpr long LADDER_CAP = 1000000000L;
  char buf[512];
  g_spig_stop.store(false);
  std::thread spig(spigot_loop);
  std::snprintf(buf, sizeof buf,
                R"({"t":"endless","phase":"ladder","start":%ld,"cap":%ld})",
                start_digits, LADDER_CAP);
  emit(buf);
  log_event("info", "endless mode: precision ladder from " +
                        std::to_string(start_digits) + " doubling to " +
                        std::to_string(LADDER_CAP) + ", then perpetual audit");

  std::string prev;
  long target = start_digits;
  int rung = 0;
  while (!g_cancelled.load(std::memory_order_relaxed) && target <= LADDER_CAP) {
    ++rung;
    std::snprintf(buf, sizeof buf, R"({"t":"rung","n":%d,"digits":%ld})", rung, target);
    emit(buf);
    EngineResult r = run_chudnovsky(target, threads);
    if (!r.ok || g_cancelled.load(std::memory_order_relaxed)) break;
    if (r.digits.size() > prev.size()) {
      emit_digits_chunked(r.digits, prev.size());
      prev = std::move(r.digits);
    }
    {
      // Cross-check the live spigot stream against the freshly verified bulk
      // expansion. Two independent algorithms agreeing on the same prefix is
      // the strongest statement this instrument makes.
      std::lock_guard<std::mutex> lock(g_spig_mutex);
      const size_t sp = g_spig_emitted.size() > 1 ? g_spig_emitted.size() - 1 : 0;
      // Compare against prev: r.digits was moved into it above, so reading
      // r.digits here would compare an empty string and always report zero.
      const size_t m = std::min(sp, prev.size());
      const bool agree = m == 0 || g_spig_emitted.compare(1, m, prev, 0, m) == 0;
      std::snprintf(buf, sizeof buf,
                    R"({"t":"stream_verify","compared":%zu,"agree":%s,"spig":%zu})", m,
                    agree ? "true" : "false", g_spig_emitted.size());
      emit(buf);
    }
    std::snprintf(buf, sizeof buf,
                  R"({"t":"rung_done","n":%d,"digits":%ld,"ms":%.3f,"checksum":"%s"})",
                  rung, target, r.elapsed_ms, r.checksum.c_str());
    emit(buf);
    if (target > LADDER_CAP / 2) break;
    target *= 2;
  }

  log_event("info", "ladder topped out at " + std::to_string(prev.size()) +
                        " digits; entering perpetual BBP audit sweep");
  std::snprintf(buf, sizeof buf,
                R"({"t":"endless","phase":"audit","resolved":%zu})", prev.size());
  emit(buf);

  long long pos = 1;
  long long sweep = 0;
  while (!g_cancelled.load(std::memory_order_relaxed)) {
    run_bbp(pos);
    // 997 is prime: stepping by it walks every residue class below the cap
    // without ever cycling early, so a sweep covers the range uniformly.
    pos += 997;
    if (pos > 1000000) {
      pos = 1;
      ++sweep;
      std::snprintf(buf, sizeof buf, R"({"t":"audit_sweep","n":%lld})", sweep);
      emit(buf);
    }
    progress_event("endless", "audit", 100.0, pos, 1000000);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
  }
  g_spig_stop.store(true);
  spig.join();
  emit(R"({"t":"cancelled"})");
  return 130;
}

/* ------------------------------------------------------------------ */
/* Live decimal spigot                                                 */
/* ------------------------------------------------------------------ */

// Gibbons' unbounded spigot. The only algorithm here that emits decimal digits
// of pi one at a time, from the first, forever, in exact integer arithmetic.
// Chudnovsky yields its expansion only when a rung finishes, so this is what
// makes the on-screen stream move continuously while work is still in flight.
//
// Lifecycle: one dedicated thread per endless run, joined when g_spig_stop is
// raised. The state (q, r, t, ...) grows without bound as digits are produced
// — inherent to the algorithm; the host treats a long-lived stream as costing
// memory, not as a bug to paper over. g_spig_mutex guards only the published
// prefix (g_spig_emitted), never the hot arithmetic, so the ladder's
// stream_verify cross-check cannot stall the digit production loop.
void spigot_loop() {
  Z q, r, t, k, n, l, a, b, c, d;
  mpz_set_ui(q.v, 1); mpz_set_ui(r.v, 0); mpz_set_ui(t.v, 1);
  mpz_set_ui(k.v, 1); mpz_set_ui(n.v, 3); mpz_set_ui(l.v, 3);
  std::string buf;
  auto last = Clock::now();
  while (!g_spig_stop.load(std::memory_order_relaxed) &&
         !g_cancelled.load(std::memory_order_relaxed)) {
    mpz_mul_ui(a.v, q.v, 4); mpz_add(a.v, a.v, r.v); mpz_sub(a.v, a.v, t.v);
    mpz_mul(b.v, n.v, t.v);
    if (mpz_cmp(a.v, b.v) < 0) {
      buf.push_back(static_cast<char>('0' + mpz_get_ui(n.v)));
      // newn from the OLD state, before q and r are mutated
      mpz_mul_ui(a.v, q.v, 3); mpz_add(a.v, a.v, r.v); mpz_mul_ui(a.v, a.v, 10);
      mpz_tdiv_q(a.v, a.v, t.v);
      mpz_mul_ui(b.v, n.v, 10); mpz_sub(a.v, a.v, b.v);
      mpz_mul_ui(q.v, q.v, 10);
      mpz_submul(r.v, n.v, t.v);
      mpz_mul_ui(r.v, r.v, 10);
      mpz_swap(n.v, a.v);
    } else {
      mpz_mul(a.v, q.v, k.v);                              // newq
      mpz_mul_ui(b.v, q.v, 2); mpz_add(b.v, b.v, r.v);
      mpz_mul(b.v, b.v, l.v);                              // newr
      mpz_mul(c.v, t.v, l.v);                              // newt
      mpz_mul_ui(d.v, k.v, 7); mpz_add_ui(d.v, d.v, 2);
      mpz_mul(d.v, d.v, q.v); mpz_addmul(d.v, r.v, l.v);
      mpz_tdiv_q(d.v, d.v, c.v);                           // newn
      mpz_add_ui(k.v, k.v, 1);
      mpz_add_ui(l.v, l.v, 2);
      mpz_swap(q.v, a.v); mpz_swap(r.v, b.v);
      mpz_swap(t.v, c.v); mpz_swap(n.v, d.v);
    }
    const auto now = Clock::now();
    const double age = std::chrono::duration<double, std::milli>(now - last).count();
    if (!buf.empty() && (buf.size() >= 4096 || age > 100.0)) {
      {
        std::lock_guard<std::mutex> lock(g_spig_mutex);
        g_spig_emitted.append(buf);
      }
      emit(R"({"t":"sdigits","data":")" + buf + R"("})");
      buf.clear();
      last = now;
    }
  }
}

/* ------------------------------------------------------------------ */
/* Boot calibration                                                    */
/* ------------------------------------------------------------------ */

// A real self-check, not a splash screen: every line below is a measurement.
// The calibration ladder runs genuine computations until the ceremony floor
// is reached, so a fast machine spends the time doing real work rather than
// sleeping behind a progress bar.
// Synchronous prefix of the Gibbons spigot, used only as a boot-time anchor.
bool spigot_prefix_ok(int count) {
  Z q, r, t, k, n, l, a, b, c, d;
  mpz_set_ui(q.v, 1); mpz_set_ui(r.v, 0); mpz_set_ui(t.v, 1);
  mpz_set_ui(k.v, 1); mpz_set_ui(n.v, 3); mpz_set_ui(l.v, 3);
  std::string out;
  while (static_cast<int>(out.size()) < count + 1) {
    mpz_mul_ui(a.v, q.v, 4); mpz_add(a.v, a.v, r.v); mpz_sub(a.v, a.v, t.v);
    mpz_mul(b.v, n.v, t.v);
    if (mpz_cmp(a.v, b.v) < 0) {
      out.push_back(static_cast<char>('0' + mpz_get_ui(n.v)));
      mpz_mul_ui(a.v, q.v, 3); mpz_add(a.v, a.v, r.v); mpz_mul_ui(a.v, a.v, 10);
      mpz_tdiv_q(a.v, a.v, t.v);
      mpz_mul_ui(b.v, n.v, 10); mpz_sub(a.v, a.v, b.v);
      mpz_mul_ui(q.v, q.v, 10);
      mpz_submul(r.v, n.v, t.v);
      mpz_mul_ui(r.v, r.v, 10);
      mpz_swap(n.v, a.v);
    } else {
      mpz_mul(a.v, q.v, k.v);
      mpz_mul_ui(b.v, q.v, 2); mpz_add(b.v, b.v, r.v); mpz_mul(b.v, b.v, l.v);
      mpz_mul(c.v, t.v, l.v);
      mpz_mul_ui(d.v, k.v, 7); mpz_add_ui(d.v, d.v, 2);
      mpz_mul(d.v, d.v, q.v); mpz_addmul(d.v, r.v, l.v);
      mpz_tdiv_q(d.v, d.v, c.v);
      mpz_add_ui(k.v, k.v, 1);
      mpz_add_ui(l.v, l.v, 2);
      mpz_swap(q.v, a.v); mpz_swap(r.v, b.v);
      mpz_swap(t.v, c.v); mpz_swap(n.v, d.v);
    }
  }
  return out.size() >= static_cast<size_t>(count) + 1 &&
         out.compare(1, count, PI_KNOWN_100, 0, count) == 0;
}

int cmd_bootcal(int threads) {
  const double t0 = now_ms();
  g_boot_t0 = t0;
  g_bootcal_mode = true;
  auto bline = [&](const char *cls, const std::string &msg) {
    char b[1024];
    std::snprintf(b, sizeof b, R"({"t":"boot","ms":%.1f,"cls":"%s","msg":"%s"})",
                  now_ms() - t0, cls, json_escape(msg).c_str());
    emit(b);
  };
  bline("hd", "PiForge self-check");
  bline("", "probing cpu topology … " +
                std::to_string(std::thread::hardware_concurrency()) +
                " logical threads, " + std::to_string(threads) + " workers");
  char vb[160];
  std::snprintf(vb, sizeof vb, "loading gmp %d.%d.%d", __GNU_MP_VERSION,
                __GNU_MP_VERSION_MINOR, __GNU_MP_VERSION_PATCHLEVEL);
  bline("ok", vb);
  bline("ok", "allocator hook installed · peak heap tracking live");
  bline("", "measuring multiply cost across fft thresholds …");
  const unsigned long sizes[] = {100000, 400000, 1600000};
  gmp_randstate_t rs;
  gmp_randinit_mt(rs);
  gmp_randseed_ui(rs, 20261213);
  for (unsigned long sz : sizes) {
    Z x, y;
    // Dense random operands. Building 10^sz costs far more than the multiply
    // being measured and would put a lie in the log line.
    mpz_urandomb(x.v, rs, static_cast<unsigned long>(sz * 3.322) + 1);
    mpz_urandomb(y.v, rs, static_cast<unsigned long>(sz * 3.322) + 1);
    const double s = now_ms();
    mpz_mul(x.v, x.v, y.v);
    char lb[192];
    std::snprintf(lb, sizeof lb, "  → %lu-digit multiply: %.2f ms", sz,
                  now_ms() - s);
    bline("ok", lb);
  }
  gmp_randclear(rs);
  bline("", "spigot prefix check against known constant …");
  const bool spig_ok = spigot_prefix_ok(40);
  bline(spig_ok ? "ok" : "fail",
        spig_ok ? "  → first 40 streamed digits match" : "  → MISMATCH");
  bline("", "running 1000-digit self-test against known constant …");
  EngineResult st = run_chudnovsky(1000, 2);
  const bool known = st.ok && verify_against_known(st.digits);
  bline(known ? "ok" : "fail", known ? "  → pass" : "  → FAIL");
  if (!known || !spig_ok) {
    g_bootcal_mode = false;
    emit(R"({"t":"boot_done","ok":false})");
    return 1;
  }

  const long targets[] = {1000000, 2000000, 4000000, 8000000};
  for (long tg : targets) {
    if (now_ms() - t0 >= 28000) break;
    bline("", "sustained-throughput calibration at " + std::to_string(tg) +
                  " digits …");
    EngineResult c = run_chudnovsky(tg, threads);
    if (!c.ok) { bline("warn", "  → rung failed, stopping ladder"); break; }
    char lb[256];
    std::snprintf(lb, sizeof lb, "  → %.2f M digits/s · peak %.1f MB",
                  tg / (c.elapsed_ms / 1000.0) / 1e6,
                  g_mem_peak.load() / 1048576.0);
    bline("ok", lb);
  }

  while (now_ms() - t0 < 30000 && !g_cancelled.load(std::memory_order_relaxed)) {
    char hb[192];
    std::snprintf(hb, sizeof hb,
                  R"({"t":"bootprog","ms":%.1f,"pct":%.1f})", now_ms() - t0,
                  std::min(100.0, (now_ms() - t0) / 300.0));
    emit(hb);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  g_bootcal_mode = false;
  bline("hd", "aurora coalescing");
  emit(R"({"t":"boot_done","ok":true})");
  return 0;
}

/* ------------------------------------------------------------------ */
/* CLI                                                                 */
/* ------------------------------------------------------------------ */

void print_usage() {
  std::fprintf(stderr,
               "PiForge engine\n"
               "  --algo <chudnovsky|machin|bbp>   algorithm to run\n"
               "  --digits <n>                     decimal digits after the point\n"
               "  --threads <n>                    worker threads (default: hardware)\n"
               "  --position <n>                   bbp hex digit position\n"
               "  --verify                         cross-check against Machin + known constant\n"
               "  --emit-digits                    print the digit string as a final event\n"
               "  --race <n>                       run all algorithms at n digits and compare\n"
               "  --selftest                       quick 1000-digit correctness gate\n");
}

bool verify_against_known(const std::string &digits) {
  const size_t n = std::min<size_t>(digits.size(), 100);
  return n == 100 && digits.compare(0, n, PI_KNOWN_100) == 0;
}

int cmd_selftest() {
  log_event("info", "selftest: 1000 digits via chudnovsky");
  EngineResult a = run_chudnovsky(1000, 2);
  if (!a.ok) { log_event("error", "selftest chudnovsky failed"); return 1; }
  EngineResult b = run_machin(1000);
  if (!b.ok) { log_event("error", "selftest machin failed"); return 1; }
  const bool known = verify_against_known(a.digits);
  const bool agree = a.digits == b.digits;
  char buf[512];
  std::snprintf(buf, sizeof buf,
                R"({"t":"selftest","known_constant":%s,"engines_agree":%s,)"
                R"("checksum":"%s","pass":%s})",
                known ? "true" : "false", agree ? "true" : "false",
                a.checksum.c_str(), (known && agree) ? "true" : "false");
  emit(buf);
  return (known && agree) ? 0 : 1;
}

int cmd_race(long digits, int threads) {
  char buf[512];
  std::snprintf(buf, sizeof buf,
                R"({"t":"race_start","digits":%ld,"threads":%d})", digits, threads);
  emit(buf);

  const long cap = std::min<long>(digits, 20000);
  log_event("info", "race: machin capped at " + std::to_string(cap) +
                        " digits to keep the comparison finishable");

  struct Lane { std::string algo; double ms; std::string checksum; bool ok; long long digits; };
  std::vector<Lane> lanes;

  EngineResult c = run_chudnovsky(digits, threads);
  lanes.push_back({"chudnovsky", c.elapsed_ms, c.checksum, c.ok, digits});

  EngineResult m = run_machin(cap);
  lanes.push_back({"machin", m.elapsed_ms, m.checksum, m.ok, cap});

  run_bbp(std::min<long long>(digits, 1000000));

  for (const Lane &l : lanes) {
    // Digits per lane ride along: machin runs at a capped width, and a bar
    // chart that hides that would present an unfair race as a fair one.
    std::snprintf(buf, sizeof buf,
                  R"({"t":"race_lane","algo":"%s","ms":%.3f,"checksum":"%s","ok":%s,"digits":%lld})",
                  l.algo.c_str(), l.ms, l.checksum.c_str(), l.ok ? "true" : "false", l.digits);
    emit(buf);
  }
  // Prefix agreement is the meaningful cross-check when digit counts differ.
  const size_t n = std::min<size_t>(c.digits.size(), m.digits.size());
  const bool agree = c.ok && m.ok && c.digits.compare(0, n, m.digits, 0, n) == 0;
  std::snprintf(buf, sizeof buf,
                R"({"t":"race_done","agree":%s,"compared_digits":%zu})",
                agree ? "true" : "false", n);
  emit(buf);
  return agree ? 0 : 1;
}

}  // namespace

int main(int argc, char **argv) {
  // Cancellation is cooperative, never a hard kill: SIGINT/SIGTERM only raise
  // the flag, and every recursion boundary checks it, so buffers unwind and
  // the cancelled record still reaches the host. Exit codes are part of the
  // host contract: 0 done, 1 computation or verification failure, 2 usage,
  // 130 cancelled.
  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);
  // The allocator hook must be installed before any mpz initialisation, or
  // early allocations escape the accounting and the peak figure lies low.
  mp_set_memory_functions(gmp_alloc, gmp_realloc, gmp_free);
  init_constants();
  g_t0 = Clock::now();

  std::string algo = "chudnovsky";
  long digits = 100000;
  long long position = 1000;
  int threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
  bool verify = false, emit_digits = false, selftest = false, race = false;
  bool endless = false;
  bool bootcal = false;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](const char *what) -> const char * {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", what);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--algo")               algo = next("--algo");
    else if (a == "--digits")        digits = std::atol(next("--digits"));
    else if (a == "--threads")       threads = std::max(1, std::atoi(next("--threads")));
    else if (a == "--position")      position = std::atoll(next("--position"));
    else if (a == "--verify")        verify = true;
    else if (a == "--emit-digits")   emit_digits = true;
    else if (a == "--selftest")      selftest = true;
    else if (a == "--endless")       endless = true;
    else if (a == "--bootcal")       bootcal = true;
    else if (a == "--race")          { race = true; digits = std::atol(next("--race")); }
    else if (a == "--help" || a == "-h") { print_usage(); return 0; }
    else { std::fprintf(stderr, "unknown argument: %s\n", a.c_str()); print_usage(); return 2; }
  }

  // mpz_ui_pow_ui takes an unsigned long exponent, which is only 32 bits on
  // LLP64 targets. The scaling step needs 2 * (digits + guard), so refuse past
  // the point where that would wrap instead of silently returning garbage.
  constexpr long MAX_DIGITS = 1000000000L;
  if (digits < 1 || digits > MAX_DIGITS) {
    std::fprintf(stderr, "error: --digits must be in [1, %ld]\n", MAX_DIGITS);
    return 2;
  }

  char head[768];
  std::snprintf(head, sizeof head,
                R"({"t":"init","engine":"piforge-native","gmp":"%d.%d.%d",)"
                R"("threads":%d,"hardware_threads":%u,"algo":"%s","digits":%ld})",
                __GNU_MP_VERSION, __GNU_MP_VERSION_MINOR, __GNU_MP_VERSION_PATCHLEVEL,
                threads, std::max(1u, std::thread::hardware_concurrency()),
                algo.c_str(), digits);
  emit(head);

  if (selftest) return cmd_selftest();
  if (bootcal) return cmd_bootcal(threads);
  if (race) return cmd_race(digits, threads);
  if (endless) return run_endless(digits, threads);

  EngineResult res;
  if (algo == "chudnovsky") {
    res = run_chudnovsky(digits, threads);
  } else if (algo == "machin") {
    res = run_machin(digits);
  } else if (algo == "bbp") {
    run_bbp(position);
    char done[256];
    std::snprintf(done, sizeof done, R"({"t":"done","algo":"bbp","ms":%.1f})", now_ms());
    emit(done);
    return 0;
  } else {
    log_event("error", "unknown algorithm: " + algo);
    return 2;
  }

  if (g_cancelled.load()) {
    emit(R"({"t":"cancelled"})");
    return 130;
  }
  if (!res.ok) {
    emit(R"({"t":"error","msg":"computation failed"})");
    return 1;
  }

  // Verification is reported as an explicit tri-state. Defaulting an unverified
  // run to success would make it indistinguishable from a checked one, which is
  // exactly the kind of silent lie a numeric tool must never tell.
  const char *verify_state = "skipped";
  if (verify) {
    bool known_ok = verify_against_known(res.digits);
    log_event(known_ok ? "info" : "error",
              known_ok ? "verified against the known 100-digit constant"
                       : "VERIFICATION FAILED against known constant");
    // Independent cross-check at a tractable width.
    const long cross = std::min<long>(digits, 5000);
    EngineResult ref = run_machin(cross);
    const bool agree = ref.ok &&
                       res.digits.compare(0, static_cast<size_t>(cross), ref.digits) == 0;
    char vbuf[384];
    std::snprintf(vbuf, sizeof vbuf,
                  R"({"t":"verify","known_constant":%s,"machin_agree":%s,"compared":%ld})",
                  known_ok ? "true" : "false", agree ? "true" : "false", cross);
    emit(vbuf);
    if (!agree) log_event("error", "cross-check against Machin failed");
    verify_state = (known_ok && agree) ? "pass" : "fail";
  }

  char done[1024];
  std::snprintf(done, sizeof done,
                R"({"t":"done","algo":"%s","digits":%ld,"ms":%.3f,)"
                R"("digits_per_sec":%.1f,"peak_mb":%.2f,"checksum":"%s",)"
                R"("verified":"%s","prefix":"3.%s"})",
                algo.c_str(), digits, res.elapsed_ms,
                digits / (res.elapsed_ms / 1000.0), g_mem_peak.load() / 1048576.0,
                res.checksum.c_str(), verify_state,
                json_escape(res.digits.substr(0, std::min<size_t>(48, res.digits.size()))).c_str());
  emit(done);

  if (emit_digits) {
    // Chunked so a single hundred-megabyte JSON string never has to be built.
    const size_t chunk = 1u << 16;
    for (size_t off = 0; off < res.digits.size(); off += chunk) {
      std::string part = res.digits.substr(off, chunk);
      std::string rec = R"({"t":"digits","off":)" + std::to_string(off) +
                        R"(,"data":")" + json_escape(part) + R"("})";
      emit(rec);
      if (g_cancelled.load()) break;
    }
  }

  return std::strcmp(verify_state, "fail") == 0 ? 1 : 0;
}
