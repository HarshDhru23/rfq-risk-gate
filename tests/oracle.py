import random
import subprocess
import sys
import tempfile
from pathlib import Path

WEIGHTS = [(100, 0, 0, 250, -75), (0, 100, 0, 150, 100), (0, 0, 100, 0, 200)]
LIMITS = (1000, 1000, 800, 1000, 750)
MARKET = """3 2
1000 1000 800
1000 750
0 0 250
0 1 -75
1 0 150
1 1 100
2 1 200
"""


def enumerate_bounds(positions, orders):
    result = []
    for weights in zip(*WEIGHTS):
        x = sum(q * w for q, w in zip(positions, weights))
        values = [x]
        for product, qty, _ in orders.values():
            values += [value + qty * weights[product] for value in values]
        result.extend((min(values), x, max(values)))
    return result


def generate(seed, steps):
    rng = random.Random(seed)
    positions = [0, 0, 0]
    live = {}
    for seq in range(1, steps + 1):
        if not live or (len(live) < 10 and rng.random() < 0.65):
            order = seq
            product = rng.randrange(3)
            action = rng.choice(["quote", "hedge"])
            qty = rng.choice([-1, 1]) * rng.randint(1, 6)
            live[order] = (product, qty, action)
            bounds = enumerate_bounds(positions, live)
            status = "accepted"
            for i, limit in enumerate(LIMITS):
                low, _, high = bounds[3*i:3*i+3]
                if low < -limit or high > limit:
                    kind = f"product={i}" if i < 3 else f"group={i-3}"
                    projected = low if low < -limit else high
                    status = f"reject {kind} projected={projected} limit={limit}"
                    del live[order]
                    break
        else:
            order = rng.choice(list(live))
            product, left, kind = live[order]
            action = rng.choice(["cancel", "release", "fill", "fill"])
            qty = 0
            status = "pending_cancel"
            if action == "release":
                del live[order]
                status = "released"
            elif action == "fill":
                qty = abs(left) if kind == "quote" else rng.randint(1, abs(left))
                delta = qty if left > 0 else -qty
                positions[product] += delta
                if left == delta:
                    del live[order]
                    status = "filled"
                else:
                    live[order] = (product, left - delta, kind)
                    status = "partial"
        state = " ".join(map(str, enumerate_bounds(positions, live)))
        yield f"{seq} {action} {order} {product} {qty}", f"{seq} {status} | {len(live)} {state}"


def main():
    with tempfile.TemporaryDirectory() as directory:
        market = Path(directory) / "market"
        trace = Path(directory) / "trace"
        market.write_text(MARKET)
        for seed in range(12):
            events, expected = zip(*generate(seed, 500))
            trace.write_text("\n".join(events))
            run = subprocess.run([sys.argv[1], market, trace, "--state"],
                                 capture_output=True, text=True, check=True)
            for event, want, got in zip(events, expected, run.stdout.splitlines(), strict=True):
                if want != got:
                    raise AssertionError(f"seed={seed} event={event}\n{want}\n{got}")


if __name__ == "__main__":
    main()
