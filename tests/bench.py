import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bench"))
from generate import generate


def run(engine, name, mode, count=1, skip=0):
    result = subprocess.run([sys.argv[1], engine, root / name, mode, str(count), str(skip)],
                            check=True, capture_output=True, text=True)
    return {k: (float(v), int(n)) for k, v, n in
            (row.split(",") for row in result.stdout.splitlines())}


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    generate(root, 42, small=True)
    for name, variant in [("mixed", "totals"), ("cache300g8", "nested"),
                          ("last50", "scan"), ("churn85", "map")]:
        assert run("pool", name, "speed")["checksum"] == run(variant, name, "speed")["checksum"]
    times = run("scan", "first5", "latency", 2)
    assert times["reject_p99"][1] == 10 and times["quote_p50"][1] == 190
    assert "quote_p999" not in times
    assert run("pool", "churn25", "latency", skip=1024)["partial_p99"][1] == 20
    assert run("pool", "mixed", "load", 1000000)["response_p99"][1] == 200
    oracle = root / "mixed.expected"
    oracle.write_text("reject 0 0 0 0 0\n")
    try:
        run("pool", "mixed", "speed")
    except subprocess.CalledProcessError as error:
        assert "event 1" in error.stderr
    else:
        raise AssertionError("mismatched oracle was ignored")
