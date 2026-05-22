// lob.cpp -- implementation of the limit-order-book engine.

#include "lob.hpp"

#include <cassert>
#include <iomanip>
#include <limits>

namespace lob {

// ---------------------------------------------------------------------------
//  Matching engine
// ---------------------------------------------------------------------------
//
// We walk the top of the opposing side, filling against resting orders FIFO
// until either (a) the aggressor's remaining qty is exhausted, (b) the
// opposing side is empty, or (c) for a limit order, the next opposing level
// is past the limit price.
//
// `BookSide` is one of the two map types -- templated so we can dispatch
// from both add_limit and market_order with a single function.

template <class BookSide>
std::vector<Fill> Book::match_against(BookSide& opposing, OrderId aggressor_id,
                                      Side aggressor_side, Price limit_price,
                                      Quantity& remaining)
{
    std::vector<Fill> fills;

    while (remaining > 0 && !opposing.empty()) {
        auto level_it = opposing.begin();
        const Price level_price = level_it->first;

        // Limit-order price guard.  If aggressor_side == Bid we need
        // level_price <= limit_price; if Ask we need level_price >= limit_price.
        if (limit_price != std::numeric_limits<Price>::min() &&
            limit_price != std::numeric_limits<Price>::max())
        {
            if (aggressor_side == Side::Bid && level_price > limit_price) break;
            if (aggressor_side == Side::Ask && level_price < limit_price) break;
        }

        Level& lvl = level_it->second;

        // FIFO: fill the oldest resting order first
        while (remaining > 0 && !lvl.orders.empty()) {
            Order& resting = lvl.orders.front();
            const Quantity traded = std::min(remaining, resting.qty);

            fills.push_back(Fill{
                .resting_id   = resting.id,
                .aggressor_id = aggressor_id,
                .price        = level_price,
                .qty          = traded,
            });

            resting.qty   -= traded;
            lvl.total_qty -= traded;
            remaining     -= traded;

            if (resting.qty == 0) {
                id_to_loc_.erase(resting.id);
                lvl.orders.pop_front();
            }
        }

        if (lvl.orders.empty()) {
            opposing.erase(level_it);  // remove empty level
        }
    }
    return fills;
}

// ---------------------------------------------------------------------------

void Book::rest_order(Order o)
{
    if (o.side == Side::Bid) {
        auto [it, _] = bids_.try_emplace(o.price);
        it->second.total_qty += o.qty;
        it->second.orders.push_back(o);
        id_to_loc_[o.id] = OrderLoc{o.side, o.price, std::prev(it->second.orders.end())};
    } else {
        auto [it, _] = asks_.try_emplace(o.price);
        it->second.total_qty += o.qty;
        it->second.orders.push_back(o);
        id_to_loc_[o.id] = OrderLoc{o.side, o.price, std::prev(it->second.orders.end())};
    }
}

// ---------------------------------------------------------------------------

std::vector<Fill> Book::add_limit(OrderId id, Side side, Price price, Quantity qty)
{
    assert(qty > 0);
    assert(id_to_loc_.find(id) == id_to_loc_.end() && "duplicate OrderId");

    std::vector<Fill> fills;
    Quantity remaining = qty;

    // Try to match before resting
    if (side == Side::Bid) {
        // Bid aggresses against asks
        fills = match_against(asks_, id, side, price, remaining);
    } else {
        fills = match_against(bids_, id, side, price, remaining);
    }

    if (remaining > 0) {
        rest_order(Order{id, side, price, remaining});
    }
    return fills;
}

// ---------------------------------------------------------------------------

std::vector<Fill> Book::market_order(OrderId id, Side side, Quantity qty)
{
    assert(qty > 0);
    Quantity remaining = qty;
    // Use sentinel limits so the price guard never trips
    if (side == Side::Bid) {
        return match_against(asks_, id, side,
                             std::numeric_limits<Price>::max(), remaining);
    } else {
        return match_against(bids_, id, side,
                             std::numeric_limits<Price>::min(), remaining);
    }
}

// ---------------------------------------------------------------------------

bool Book::cancel(OrderId id)
{
    auto loc_it = id_to_loc_.find(id);
    if (loc_it == id_to_loc_.end()) return false;

    const OrderLoc loc = loc_it->second;
    id_to_loc_.erase(loc_it);

    if (loc.side == Side::Bid) {
        auto level_it = bids_.find(loc.price);
        assert(level_it != bids_.end());
        level_it->second.total_qty -= loc.it->qty;
        level_it->second.orders.erase(loc.it);
        if (level_it->second.orders.empty()) bids_.erase(level_it);
    } else {
        auto level_it = asks_.find(loc.price);
        assert(level_it != asks_.end());
        level_it->second.total_qty -= loc.it->qty;
        level_it->second.orders.erase(loc.it);
        if (level_it->second.orders.empty()) asks_.erase(level_it);
    }
    return true;
}

// ---------------------------------------------------------------------------
//  Queries
// ---------------------------------------------------------------------------

std::optional<Price> Book::best_bid() const noexcept
{
    return bids_.empty() ? std::nullopt : std::optional<Price>{bids_.begin()->first};
}

std::optional<Price> Book::best_ask() const noexcept
{
    return asks_.empty() ? std::nullopt : std::optional<Price>{asks_.begin()->first};
}

std::optional<double> Book::mid() const noexcept
{
    auto bb = best_bid();
    auto ba = best_ask();
    if (!bb || !ba) return std::nullopt;
    return (static_cast<double>(*bb) + static_cast<double>(*ba)) * 0.5;
}

std::optional<Price> Book::spread() const noexcept
{
    auto bb = best_bid();
    auto ba = best_ask();
    if (!bb || !ba) return std::nullopt;
    return *ba - *bb;
}

Quantity Book::volume_at(Side side, Price price) const noexcept
{
    if (side == Side::Bid) {
        auto it = bids_.find(price);
        return it == bids_.end() ? 0 : it->second.total_qty;
    } else {
        auto it = asks_.find(price);
        return it == asks_.end() ? 0 : it->second.total_qty;
    }
}

std::size_t Book::level_count(Side side) const noexcept
{
    return side == Side::Bid ? bids_.size() : asks_.size();
}

// ---------------------------------------------------------------------------
//  Pretty-print
// ---------------------------------------------------------------------------

void Book::print(std::ostream& os, std::size_t depth) const
{
    os << "         ASKS\n";
    os << "  price   |   qty   |  #orders\n";
    os << "----------+---------+---------\n";

    // Collect asks ascending up to depth, then print in reverse
    std::vector<std::pair<Price, const Level*>> ask_levels;
    for (auto& [p, lvl] : asks_) {
        ask_levels.emplace_back(p, &lvl);
        if (ask_levels.size() == depth) break;
    }
    for (auto it = ask_levels.rbegin(); it != ask_levels.rend(); ++it) {
        os << "  " << std::setw(7) << it->first
           << " | " << std::setw(7) << it->second->total_qty
           << " | " << std::setw(7) << it->second->orders.size() << '\n';
    }
    if (ask_levels.empty()) os << "  (empty)\n";

    if (auto sp = spread()) {
        os << "  ------- spread = " << *sp << " (mid = " << *mid() << ")\n";
    } else {
        os << "  ------- spread = N/A\n";
    }

    std::size_t bd = 0;
    for (auto& [p, lvl] : bids_) {
        os << "  " << std::setw(7) << p
           << " | " << std::setw(7) << lvl.total_qty
           << " | " << std::setw(7) << lvl.orders.size() << '\n';
        if (++bd == depth) break;
    }
    if (bids_.empty()) os << "  (empty)\n";

    os << "----------+---------+---------\n";
    os << "         BIDS\n";
    os << "  total orders = " << order_count() << "\n\n";
}

}  // namespace lob
