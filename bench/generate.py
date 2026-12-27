"""Deterministic replay inputs. The shared one-product cases include oracle states."""
import argparse
import hashlib
import json
import random
from pathlib import Path


def expected(events, limit):
    # Rebuild endpoints from the live orders, independently of the gate.
    position = 0
    live = {}
    for seq, (action, order, _, qty) in enumerate(events, 1):
        if action in ("quote", "hedge"):
            live[seq] = qty
            low = position + sum(min(0, q) for q in live.values())
            high = position + sum(max(0, q) for q in live.values())
            status = "accepted"
            if max(-low, high) > limit:
                del live[seq]
                status = "reject"
        elif action == "fill":
            delta = qty if live[order] > 0 else -qty
            position += delta
            live[order] -= delta
            status = "partial" if live[order] else "filled"
            if not live[order]:
                del live[order]
        elif action == "release":
            del live[order]
            status = "released"
        else:
            status = "pending_cancel"
        low = position + sum(min(0, q) for q in live.values())
        high = position + sum(max(0, q) for q in live.values())
        yield status, len(live), low, position, high, abs(live.get(order, 0))


def mixed(rng, rounds):
    for i in range(rounds):
        # Both fills after the cancel request and partial releases are legal.
        base = i * 10
        sign = rng.choice((-1, 1)) if i else 1
        size = rng.randint(6, 9) if i else 8
        yield "quote", base + 1, 0, sign * size
        yield "hedge", base + 2, 0, -sign * size
        yield "quote", base + 3, 0, sign * (11 - size) if i else 4
        yield "cancel", base + 2, 0, 0
        yield "fill", base + 2, 0, size - 1
        yield "release", base + 2, 0, 0
        yield "fill", base + 1, 0, size
        yield "hedge", base + 8, 0, -sign
        yield "cancel", base + 8, 0, 0
        yield "fill", base + 8, 0, 1


def churn(rng, count, rounds):
    ids = list(range(1, count + 1))
    for i in ids:
        yield "hedge", i, 0, 3 if i % 2 else -3
    seq = count
    for _ in range(rounds):
        slot = rng.randrange(count)
        order = ids[slot]
        yield "cancel", order, 0, 0
        yield "fill", order, 0, 1
        finish = rng.choice(("fill", "release"))
        yield finish, order, 0, 2 if finish == "fill" else 0
        seq += 4
        ids[slot] = seq
        yield "hedge", seq, 0, 3 if slot % 2 == 0 else -3


def generate(directory, seed, small=False):
    directory.mkdir(parents=True, exist_ok=True)
    manifest = {}

    def write(name, events, groups=0, products=1, limit=1_000_000, fail=None,
              skip=0, shared=False):
        events = list(events)
        prefix = directory / name
        with prefix.with_suffix(".market").open("w") as f:
            n = 48 if products > 1 else groups
            print(products, n, file=f)
            print(*([limit * 100] * products), file=f)
            print(*(300 if g == fail else 100_000_000 for g in range(n)), file=f)
            for p in range(products):
                for g in range(groups):
                    print(p, (p + g) % n, 100 if g == fail else 75 + g, file=f)
        with prefix.with_suffix(".trace").open("w") as f:
            for seq, event in enumerate(events, 1):
                print(seq, *event, file=f)
        if shared:
            with prefix.with_suffix(".expected").open("w") as f:
                for row in expected(events, limit):
                    print(*row, file=f)
        manifest[name] = dict(seed=seed, events=len(events), skip=skip, groups=groups,
                              hashes={p.suffix: hashlib.sha256(p.read_bytes()).hexdigest()
                                      for p in sorted(directory.glob(name + ".*"))})

    rng = random.Random(seed)
    buys = [("quote", i, 0, rng.randint(1, 3)) for i in range(1, 301)]
    for groups in (0, 1, 8, 17):
        write(f"burst{groups}", buys, groups, limit=1000, shared=groups == 0)
        for products in (300, 4096):
            symbols = list(range(products))
            random.Random(seed).shuffle(symbols)
            orders = [("quote", i, p, 1) for i, p in enumerate(symbols, 1)]
            write(f"cache{products}g{groups}", orders, groups, products)

    write("mixed", mixed(random.Random(seed), 20 if small else 20000), limit=10, shared=True)
    for pct in (25, 85):
        count = round(4096 * pct / 100)
        write(f"churn{pct}", churn(random.Random(seed), count, 20 if small else 4096), skip=count)
    for rate in (0, 5, 50):
        rejects = [i % 100 < rate for i in range(100 if small else 10000)]
        random.Random(seed).shuffle(rejects)
        events = []
        for reject in rejects:
            order = len(events) + 1
            events.append(("quote", order, 0, 4 if reject else 3))
            if not reject:
                events.append(("release", order, 0, 0))
        for location, group in (("first", 0), ("last", 16)):
            write(f"{location}{rate}", events, 17, fail=group)

    rng = random.Random(seed)
    with (directory / "margin.txt").open("w") as f:
        print(0, 8, 8, 4, 12, file=f)
        for _ in range(4095):
            x = rng.randint(-10, 10)
            buy, sell = rng.randint(0, 10 - x), rng.randint(0, 10 + x)
            qty = rng.choice((-1, 1)) * rng.randint(1, 10)
            current = max(x + buy, sell - x)
            projected = max(x + buy + max(qty, 0), sell - x - min(qty, 0))
            print(x, buy, sell, qty, projected if projected > current else -1, file=f)
    (directory / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()
    generate(args.directory, args.seed)
