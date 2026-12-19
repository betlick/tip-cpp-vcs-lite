"""Optional NFR-03 acceptance run with the installed Release executable (Python 3.8+)."""
import argparse
import platform
import subprocess
import tempfile
import time
from pathlib import Path


def measure(executable, root):
    def run(*args):
        start = time.perf_counter()
        result = subprocess.run([executable, *args], cwd=root, check=True,
                                stdout=subprocess.PIPE, text=True, timeout=120)
        return time.perf_counter() - start, result.stdout

    def check(condition, message):
        if not condition:
            raise RuntimeError(message)

    run("init")
    data = bytearray(100_000)
    for i in range(1000):
        (root / f"file-{i:04}.bin").write_bytes(data)
    run("commit", "-m", "baseline")
    rows = []
    first = root / "file-0000.bin"
    for version in range(1, 4):
        data[0] = version
        first.write_bytes(data)
        status, output = run("status")
        check(output.strip() == "modified: file-0000.bin", output)
        commit, _ = run("commit", "-m", f"version-{version}")
        rows.append([status, commit])

    print("run     status     commit   checkout  (seconds)")
    for version, row in enumerate(rows, 1):
        checkout, _ = run("checkout", f"{version + 1:06}")
        row.append(checkout)
        data[0] = version
        check(first.read_bytes() == data, "Incorrect restored bytes")
        check(run("status")[1].strip() == "Working directory is clean.", "Dirty checkout")
        print(version, *(f"{seconds:10.3f}" for seconds in row))
    check(max(max(row) for row in rows) <= 10, "NFR-03 exceeded 10 seconds")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vcslite-bench-") as directory:
        print(platform.platform(), platform.machine(), directory)
        measure(args.executable.resolve(strict=True), Path(directory))
