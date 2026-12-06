// SPDX-License-Identifier: GPL-3.0-or-later
// TlCounts (include/nxrt/tl_counts.h): a counter set every guest thread writes into its own block, so a hot call costs a relaxed load and
// store instead of a locked add on a line shared by every core. The read side sums every block ever made, including threads that exited.
#include "test_framework.h"

#include <cstdint>
#include <thread>
#include <vector>

#include "nxrt/tl_counts.h"

NXTEST_GROUP(tl_counts)

namespace {

struct TagA {};
struct TagB {};
nxrt::TlCounts<4, TagA> g_counts;      // file scope: the blocks of threads that exited stay in it, as in the runtime
nxrt::TlCounts<2, TagB> g_other;

}  // namespace

NXTEST(counts_sum_and_clear) {
    g_counts.clear();
    for (int i = 0; i < 3; i++) g_counts.add(0);
    for (int i = 0; i < 2; i++) g_counts.add(1);
    CHECK_EQ(g_counts.sum(0), 3ull);
    CHECK_EQ(g_counts.sum(1), 2ull);
    CHECK_EQ(g_counts.sum(2), 0ull);
    CHECK_EQ(g_counts.sum(3), 0ull);
    CHECK_EQ(g_counts.total(), 5ull);
    g_counts.clear();
    CHECK_EQ(g_counts.total(), 0ull);
}

NXTEST(a_second_counter_set_is_independent) {
    g_other.clear();
    g_other.add(0);
    g_other.add(1);
    CHECK_EQ(g_other.total(), 2ull);
    CHECK_EQ(g_counts.total(), 0ull);      // the previous test cleared it, and nothing has counted since
}

NXTEST(counts_of_exited_threads_stay_in_sum) {
    g_counts.clear();
    constexpr int kThreads = 4;
    constexpr int kEach = 10000;
    std::vector<std::thread> ts;
    for (int t = 0; t < kThreads; t++) {
        ts.emplace_back([t] {
            for (int i = 0; i < kEach; i++) g_counts.add(static_cast<size_t>(t));
        });
    }
    for (auto& th : ts) th.join();
    for (int t = 0; t < kThreads; t++) CHECK_EQ(g_counts.sum(static_cast<size_t>(t)), static_cast<uint64_t>(kEach));
    CHECK_EQ(g_counts.total(), static_cast<uint64_t>(kThreads) * kEach);
    g_counts.clear();
}
