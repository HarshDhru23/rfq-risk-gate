"""Summarize repeated measurements and render the two publication plots."""
import csv
import math
import statistics
import sys
from collections import defaultdict
from pathlib import Path


def plot(path, title, subtitle, labels, series, log=False):
    colors = ("#086966", "#894423")
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 720 380">',
           '<rect width="720" height="380" fill="#fcfcf9"/>',
           '<g font-family="sans-serif" fill="#203035" font-size="14">']

    def text(x, y, value, attrs=""):
        svg.append(f'<text x="{x}" y="{y}" {attrs}>{value}</text>')

    text(32, 36, title, 'font-size="21" font-weight="bold"')
    text(32, 61, subtitle)
    high = max(max(v) for v in series.values())
    step = max(1, math.ceil(high / 50) * 10)
    ticks = [10**i for i in range(math.ceil(math.log10(high)) + 1)] if log else range(0, 6 * step, step)

    def y(value):
        scale = math.log10(value) / math.log10(ticks[-1]) if log else value / ticks[-1]
        return 324 - 208 * scale

    for v in ticks:
        svg.append(f'<path d="M78 {y(v)}h612" stroke="#d6dfdd"/>')
        text(68, y(v) + 5, f"{v:,}", 'text-anchor="end"')
    for i, label in enumerate(labels):
        x = 78 + (i + 0.5) * 612 / len(labels)
        text(x, 356, label, 'text-anchor="middle"')
    for index, (name, values) in enumerate(series.items()):
        color = colors[index]
        text(80 + index * 120, 92, name, f'fill="{color}" font-weight="bold"')
        for i, value in enumerate(values):
            x = 78 + (i + 0.5) * 612 / len(labels) + (index - 0.5) * 55
            svg.append(f'<rect x="{x-23}" y="{y(value)}" width="46" height="{324-y(value)}" fill="{color}"/>')
            text(x, y(value) - 7, f"{value:,g}", 'text-anchor="middle"')
    path.write_text("\n".join(svg + ["</g></svg>\n"]))


def main(root):
    data = defaultdict(list)
    for source in ["speed", "counters", "allocations", "latency", "peers", "buckets"]:
        path = root / f"{source}.csv"
        if not path.exists():
            continue
        with path.open() as f:
            for r in csv.DictReader(f):
                k = r["metric"]
                if k == "checksum":
                    continue
                value = float(r["value"])
                if source == "counters" and k not in ("peak", "accepted", "rejected"):
                    k += "_per_event"
                    value /= int(r["samples"])
                data[source, r["case"], r["engine"], r["pass"], k].append(value)
    with (root / "summary.csv").open("w") as f:
        writer = csv.writer(f)
        writer.writerow(["source", "case", "engine", "pass", "metric", "runs", "min", "median", "max"])
        for key, values in sorted(data.items()):
            writer.writerow([*key, len(values), min(values), statistics.median(values), max(values)])
    if (root / "latency.csv").exists():
        groups = [0, 1, 8, 17]
        quotes = {e: [statistics.median(data["latency", f"burst{g}", e, "latency", "quote_p99"])
                      for g in groups] for e in ["pool", "map"]}
        plot(root / "quotes.svg", "Accepted quotes by group count",
             "Median p99 in ns across ten runs, including clock overhead",
             ["0 groups", "1 group", "8 groups", "17 groups"], quotes)
    if (root / "peers.csv").exists():
        loads = ["50", "80", "95"]
        responses = {e: [statistics.median(data["peers", "mixed", e, p, "response_p99"])
                         for p in loads] for e in ["pool", "tickrail"]}
        plot(root / "load.svg", "Response time from scheduled arrival",
             "Median p99 in ns (log scale) by share of the slower measured rate",
             [p + "%" for p in loads], responses, log=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
