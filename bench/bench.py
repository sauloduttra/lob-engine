"""Python reference benchmark for the LOB.

Implements the same operations using `sortedcontainers.SortedDict` so the
comparison vs the C++ engine is apples-to-apples (same order book semantics,
same seed, same op mix).

Note: this is NOT a serious production Python LOB.  It exists to show the
roof of what pure-Python data structures can deliver on identical workloads.

Usage:
    pip install sortedcontainers
    python bench/bench.py [n_events]
"""
from __future__ import annotations

import random
import sys
import time
from collections import deque
from dataclasses import dataclass

try:
    from sortedcontainers import SortedDict
except ImportError:
    print("This benchmark requires `sortedcontainers`.  Install with:")
    print("    pip install sortedcontainers")
    sys.exit(1)


@dataclass(slots=True)
class Order:
    id: int
    side: str        # 'B' or 'A'
    price: int
    qty: int


class Book:
    """LOB using SortedDict for price levels.

    bids: SortedDict[price] = (total_qty, deque[Order])  -- iterate in reverse for best bid
    asks: SortedDict[price] = (total_qty, deque[Order])  -- best ask is .peekitem(0)
    """

    def __init__(self) -> None:
        self.bids: SortedDict = SortedDict()
        self.asks: SortedDict = SortedDict()
        # id -> (side, price, Order reference held in the deque)
        self.id_to_loc: dict[int, tuple[str, int, Order]] = {}

    # ---- core ops ---------------------------------------------------------

    def add_limit(self, oid: int, side: str, price: int, qty: int) -> None:
        # Match first if marketable
        if side == "B":
            while qty > 0 and self.asks:
                best_ask = self.asks.peekitem(0)[0]
                if best_ask > price:
                    break
                qty = self._match_top(self.asks, qty)
        else:
            while qty > 0 and self.bids:
                best_bid = self.bids.peekitem(-1)[0]
                if best_bid < price:
                    break
                qty = self._match_top(self.bids, qty, from_top=True)

        if qty > 0:
            book_side = self.bids if side == "B" else self.asks
            if price not in book_side:
                book_side[price] = [0, deque()]
            book_side[price][0] += qty
            order = Order(oid, side, price, qty)
            book_side[price][1].append(order)
            self.id_to_loc[oid] = (side, price, order)

    def _match_top(self, opposing: SortedDict, qty: int,
                   from_top: bool = False) -> int:
        # from_top=True -> bids side; we pop from the back (highest price = best bid)
        idx = -1 if from_top else 0
        level_price, level = opposing.peekitem(idx)
        total_qty, queue = level
        while qty > 0 and queue:
            resting = queue[0]
            traded = qty if qty <= resting.qty else resting.qty
            resting.qty -= traded
            level[0] -= traded
            qty -= traded
            if resting.qty == 0:
                self.id_to_loc.pop(resting.id, None)
                queue.popleft()
        if not queue:
            del opposing[level_price]
        return qty

    def cancel(self, oid: int) -> bool:
        loc = self.id_to_loc.pop(oid, None)
        if loc is None:
            return False
        side, price, order = loc
        book_side = self.bids if side == "B" else self.asks
        level = book_side.get(price)
        if level is None:
            return False
        # remove from deque; this is O(n) in deque length but levels are usually small
        level[0] -= order.qty
        try:
            level[1].remove(order)
        except ValueError:
            return False
        if not level[1]:
            del book_side[price]
        return True

    # ---- queries ----------------------------------------------------------

    def best_bid(self):
        return None if not self.bids else self.bids.peekitem(-1)[0]

    def best_ask(self):
        return None if not self.asks else self.asks.peekitem(0)[0]

    def order_count(self) -> int:
        return len(self.id_to_loc)


# ---------------------------------------------------------------------------
#  Event generation (mirror bench.cpp exactly)
# ---------------------------------------------------------------------------

def generate_events(n: int, seed: int = 42):
    rng = random.Random(seed)
    events = []
    live = []
    next_id = 1
    for _ in range(n):
        do_cancel = bool(live) and (rng.randint(0, 3) == 0)
        if do_cancel:
            idx = rng.randint(0, len(live) - 1)
            oid = live[idx]
            live[idx] = live[-1]
            live.pop()
            events.append(("C", oid, "B", 0, 0))
        else:
            oid = next_id
            next_id += 1
            s = "B" if rng.randint(0, 1) == 0 else "A"
            p = rng.randint(9_000, 11_000)
            q = rng.randint(1, 100)
            live.append(oid)
            events.append(("A", oid, s, p, q))
    return events


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 1_000_000
    print("== Python LOB reference benchmark ==")
    print(f"  generating {n} events (seed=42, 25% cancels)...")
    events = generate_events(n, seed=42)

    book = Book()

    t0 = time.perf_counter()
    adds = cancels = 0
    for op, oid, s, p, q in events:
        if op == "A":
            book.add_limit(oid, s, p, q)
            adds += 1
        else:
            book.cancel(oid)
            cancels += 1
    t1 = time.perf_counter()

    secs = t1 - t0
    print()
    print(f"  events            : {n}  (adds={adds}, cancels={cancels})")
    print(f"  time              : {secs:.4f} s")
    print(f"  throughput        : {n / secs / 1e6:.4f} M ops/s")
    print(f"  avg latency       : {secs * 1e9 / n:.1f} ns/op")
    print(f"  resting at end    : {book.order_count()} orders")


if __name__ == "__main__":
    main()
