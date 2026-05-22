// test_lob.cpp -- invariant tests for the LOB.
//
// Assert-based, no test framework needed.  Each test is one function.
// `main` runs them all and reports pass/fail.

#include "../src/lob.hpp"

#include <cassert>
#include <cstdio>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

using namespace lob;

// ---------------------------------------------------------------------------
//  Mini helpers
// ---------------------------------------------------------------------------

struct TestCase { const char* name; void (*fn)(); };
static std::vector<TestCase> g_tests;

#define TEST(name)                                       \
    static void name();                                  \
    static int reg_##name = (g_tests.push_back({#name, &name}), 0); \
    static void name()

// ---------------------------------------------------------------------------
//  Tests
// ---------------------------------------------------------------------------

TEST(empty_book_has_no_bbo)
{
    Book b;
    assert(!b.best_bid().has_value());
    assert(!b.best_ask().has_value());
    assert(!b.mid().has_value());
    assert(!b.spread().has_value());
    assert(b.order_count() == 0);
}

TEST(single_resting_limit_sets_bbo)
{
    Book b;
    auto fills = b.add_limit(1, Side::Bid, 100, 50);
    assert(fills.empty());
    assert(b.best_bid() == 100);
    assert(!b.best_ask().has_value());
    assert(b.volume_at(Side::Bid, 100) == 50);
    assert(b.order_count() == 1);
}

TEST(two_levels_each_side_compute_spread_and_mid)
{
    Book b;
    b.add_limit(1, Side::Bid, 99,  10);
    b.add_limit(2, Side::Bid, 100, 20);   // best bid
    b.add_limit(3, Side::Ask, 101, 30);   // best ask
    b.add_limit(4, Side::Ask, 102, 40);

    assert(b.best_bid() == 100);
    assert(b.best_ask() == 101);
    assert(b.spread()   == 1);
    assert(b.mid()      == 100.5);
}

TEST(cancel_removes_order_and_updates_bbo)
{
    Book b;
    b.add_limit(1, Side::Bid, 100, 50);
    b.add_limit(2, Side::Bid,  99, 20);
    assert(b.best_bid() == 100);

    assert(b.cancel(1) == true);
    assert(b.best_bid() == 99);          // cancelling top reveals next level
    assert(b.cancel(1) == false);        // already gone
    assert(b.order_count() == 1);
}

TEST(fifo_time_priority_within_a_level)
{
    Book b;
    b.add_limit(1, Side::Bid, 100, 50);   // first in queue
    b.add_limit(2, Side::Bid, 100, 30);   // second in queue
    b.add_limit(3, Side::Bid, 100, 10);   // third

    auto fills = b.market_order(99, Side::Ask, 60);  // 60 should hit id=1 then id=2
    assert(fills.size() == 2);
    assert(fills[0].resting_id == 1 && fills[0].qty == 50);
    assert(fills[1].resting_id == 2 && fills[1].qty == 10);
    // id=2 should have 20 remaining
    assert(b.volume_at(Side::Bid, 100) == 30);
}

TEST(market_order_walks_multiple_levels)
{
    Book b;
    b.add_limit(1, Side::Ask, 101, 10);
    b.add_limit(2, Side::Ask, 102, 20);
    b.add_limit(3, Side::Ask, 103, 30);

    auto fills = b.market_order(99, Side::Bid, 45);  // 10 + 20 + 15
    assert(fills.size() == 3);
    assert(fills[0].qty == 10 && fills[0].price == 101);
    assert(fills[1].qty == 20 && fills[1].price == 102);
    assert(fills[2].qty == 15 && fills[2].price == 103);
    assert(b.best_ask() == 103);
    assert(b.volume_at(Side::Ask, 103) == 15);
}

TEST(crossing_limit_self_matches)
{
    Book b;
    b.add_limit(1, Side::Ask, 100, 50);
    auto fills = b.add_limit(2, Side::Bid, 100, 30);   // buy 30 at 100, ask sits at 100
    assert(fills.size() == 1);
    assert(fills[0].qty == 30 && fills[0].price == 100);
    assert(b.volume_at(Side::Ask, 100) == 20);
    assert(!b.best_bid().has_value());                  // bid was fully consumed by match
}

TEST(crossing_limit_leaves_residue_on_book)
{
    Book b;
    b.add_limit(1, Side::Ask, 100, 30);
    auto fills = b.add_limit(2, Side::Bid, 100, 50);   // buy 50, only 30 available
    assert(fills.size() == 1 && fills[0].qty == 30);
    // remaining 20 should rest at 100 as a bid
    assert(b.best_bid() == 100);
    assert(b.volume_at(Side::Bid, 100) == 20);
    assert(!b.best_ask().has_value());
}

TEST(limit_does_not_cross_below_marketable_price)
{
    Book b;
    b.add_limit(1, Side::Ask, 102, 50);
    auto fills = b.add_limit(2, Side::Bid, 101, 30);   // 101 < 102, no trade
    assert(fills.empty());
    assert(b.best_bid() == 101 && b.best_ask() == 102);
}

TEST(insufficient_liquidity_market_partially_fills)
{
    Book b;
    b.add_limit(1, Side::Ask, 100, 10);
    auto fills = b.market_order(99, Side::Bid, 50);
    assert(fills.size() == 1 && fills[0].qty == 10);   // only 10 available
    // no resting on the aggressor side
    assert(!b.best_bid().has_value());
    assert(!b.best_ask().has_value());
}

TEST(volume_invariant_holds_after_many_ops)
{
    Book b;
    // Inject 1000 orders alternating side, cancel ~half, then check volume
    Quantity in_volume_bid = 0, in_volume_ask = 0;
    for (OrderId id = 1; id <= 1000; ++id) {
        Side s = (id % 2 == 0) ? Side::Bid : Side::Ask;
        // Make sure they don't cross: bids 50..70, asks 80..100
        Price p = (s == Side::Bid) ? 50 + (id % 21) : 80 + (id % 21);
        Quantity q = 1 + (id % 5);
        b.add_limit(id, s, p, q);
        if (s == Side::Bid) in_volume_bid += q; else in_volume_ask += q;
    }
    // Cancel even ids (those were bids).  We just check that all bid volume
    // disappears -- exact per-id accounting isn't needed for the invariant.
    for (OrderId id = 2; id <= 1000; id += 2) b.cancel(id);
    // Recompute total bid volume by sum across levels
    Quantity actual_bid = 0;
    for (Price p = 50; p <= 70; ++p) actual_bid += b.volume_at(Side::Bid, p);
    assert(actual_bid == 0);             // all bids cancelled

    // Ask side untouched
    Quantity actual_ask = 0;
    for (Price p = 80; p <= 100; ++p) actual_ask += b.volume_at(Side::Ask, p);
    assert(actual_ask == in_volume_ask);
}

// ---------------------------------------------------------------------------
//  Runner
// ---------------------------------------------------------------------------

int main()
{
    int passed = 0, failed = 0;
    for (const auto& t : g_tests) {
        try {
            t.fn();
            std::printf("  [ok]   %s\n", t.name);
            ++passed;
        } catch (const std::exception& e) {
            std::printf("  [FAIL] %s -- %s\n", t.name, e.what());
            ++failed;
        } catch (...) {
            std::printf("  [FAIL] %s -- unknown exception\n", t.name);
            ++failed;
        }
    }
    std::printf("\n  %d passed, %d failed (of %zu)\n",
                passed, failed, g_tests.size());
    return failed == 0 ? 0 : 1;
}
