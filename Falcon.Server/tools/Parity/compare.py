"""Run an identical behavior pack against a pinned BDS and a Falcon Linux build."""

import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
from queue import Empty, Queue
import re
import shutil
import subprocess
import sys
import tempfile
from threading import Thread
import time
import zipfile

PACK = Path(__file__).resolve().parent / "pack"
BDS_VERSION = "1.26.70.3"
BDS_SHA256 = "495b0440c31fe2eb721fe9a3c57144456dda202e70c464fac96dc501670560fb"
MARKER = "FALCON_PARITY "
PROPERTIES = """level-name=Parity
level-seed=12345
server-port=29132
server-portv6=29133
online-mode=true
allow-list=true
enable-lan-visibility=false
allow-cheats=true
content-log-console-output-enabled=true
emit-server-telemetry=false
check-version-updates=false
"""


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def prepare(folder, port=29132):
    shutil.copytree(PACK, folder / "behavior_packs" / "parity")
    header = json.loads((PACK / "manifest.json").read_text())["header"]
    world = folder / "worlds" / "Parity"
    world.mkdir(parents=True)
    (world / "world_behavior_packs.json").write_text(json.dumps([
        {"pack_id": header["uuid"], "version": header["version"]}
    ]))
    (folder / "server.properties").write_text(
        PROPERTIES.replace("29133", str(port + 1)).replace("29132", str(port)))


class Trace:
    def __init__(self):
        self.names = []
        self.rows = {}

    def feed(self, line):
        if MARKER not in line:
            return False
        raw = re.sub(r"\x1b\[[0-9;]*m", "", line.split(MARKER, 1)[1]).strip()
        record = json.loads(raw)
        if not isinstance(record, dict):
            raise ValueError("Invalid parity record")
        if "fatal" in record:
            raise ValueError(record["fatal"])
        if "begin" in record:
            names = record["begin"]
            if (self.rows or record.get("offset") != len(self.names) or not isinstance(names, list) or not names
                    or not all(isinstance(n, str) and re.fullmatch(r"[a-z0-9_.]+", n) for n in names)
                    or len(set(names)) != len(names) or set(names).intersection(self.names)):
                raise ValueError("Invalid scenario list")
            self.names.extend(names)
        elif "end" in record:
            if not self.names or record["end"] != len(self.names) or list(self.rows) != self.names:
                raise ValueError("Incomplete trace")
            return True
        else:
            name = record.pop("name", None)
            if (len(self.rows) >= len(self.names) or name != self.names[len(self.rows)]
                    or set(record) not in ({"value"}, {"error"}) or record.get("value", []) is None):
                raise ValueError(f"Unexpected result for {name}")
            self.rows[name] = record
        return False


def run(command, folder, timeout=1080):
    lines = Queue()
    tail = deque(maxlen=16)
    trace = Trace()

    def read(stream):
        for line in stream:
            lines.put(line.rstrip())
        lines.put(None)

    with subprocess.Popen(command, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace",
                          env={**os.environ, "LD_LIBRARY_PATH": str(folder)}) as process:
        reader = Thread(target=read, args=(process.stdout,), daemon=True)
        reader.start()
        deadline = time.monotonic() + timeout
        try:
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    raise Empty
                line = lines.get(timeout=left)
                if line is None:
                    raise RuntimeError("Server exited before the end of the suite")
                tail.append(line)
                if trace.feed(line):
                    process.stdin.write("stop\n")
                    process.stdin.flush()
                    code = process.wait(timeout=20)
                    if code:
                        raise RuntimeError(f"Server exited with status {code}")
                    return trace.rows
        except Empty as exc:
            raise TimeoutError(f"No complete trace in {timeout}s") from exc
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            reader.join(timeout=2)
            if sys.exc_info()[0]:
                for line in tail:
                    print("  |", line[:500], file=sys.stderr)


def near(reference, actual):
    """Random behaviour: {"approx": {name: number}, "tolerance": {name: number}}, each number within its tolerance."""
    a, b = reference.get("value"), actual.get("value")
    if not isinstance(a, dict) or not isinstance(b, dict) or "approx" not in a or "approx" not in b:
        return False
    if a["tolerance"] != b["tolerance"] or a["approx"].keys() != b["approx"].keys():
        return False
    for name, left in a["approx"].items():
        right = b["approx"][name]
        if left is None or right is None:
            if left is not right:
                return False
        elif abs(left - right) > a["tolerance"][name]:
            return False
    return True


def compare(bds, falcon):
    if not bds or list(bds) != list(falcon):
        raise ValueError("Scenario lists differ or are empty")
    outcomes = {}
    for name, reference in bds.items():
        actual = falcon[name]
        if "error" in reference or "error" in actual:
            status = "error"
        elif json.dumps(reference, sort_keys=True) == json.dumps(actual, sort_keys=True) or near(reference, actual):
            status = "match"
        else:
            status = "difference"
        outcomes[name] = {"status": status, "bds": reference, "falcon": actual}
    return outcomes


def report(result, output):
    output.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
    rows = result.get("cases", {})
    lines = ["## Bedrock parity", "", f"BDS {BDS_VERSION} and Falcon `{result['commit']}`", ""]
    if "failure" in result:
        lines.append("Comparison incomplete. See the run log and JSON report.")
        code = 2
    else:
        counts = {s: sum(r["status"] == s for r in rows.values()) for s in ("match", "difference", "error")}
        lines += [f"{counts['match']} matched, {counts['difference']} differed, {counts['error']} errored.", ""]
        code = 2 if counts["error"] else int(counts["difference"] > 0)
        for name, row in rows.items():
            if row["status"] != "match":
                lines += [f"### {name} ({row['status']})", "", "```json",
                          json.dumps(row, ensure_ascii=False, indent=2), "```", ""]
    summary = "\n".join(lines)
    print(summary)
    if os.getenv("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as out:
            print(summary, file=out)
    return code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--falcon", type=Path, required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--protocol-info", type=Path, required=True)
    parser.add_argument("--bds-zip", type=Path)
    parser.add_argument("--output", type=Path, default=Path("parity.json"))
    args = parser.parse_args()
    result = {"commit": args.commit, "bds": BDS_VERSION, "bds_sha256": BDS_SHA256}
    stage = "setup"
    try:
        version = re.search(r'MINECRAFT_VERSION_NETWORK\s*=\s*"([^"]+)"', args.protocol_info.read_text())
        if not version or version[1] != BDS_VERSION.rsplit(".", 1)[0]:
            raise ValueError("Update the BDS pin for this Falcon network version")
        result["falcon_sha256"] = digest(args.falcon)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = args.bds_zip or root / "bds.zip"
            if not args.bds_zip:
                subprocess.run(["curl", "--http1.1", "--retry", "2", "--max-time", "90", "-fsSL",
                                "-A", "Mozilla/5.0", "-o", str(archive),
                                f"https://www.minecraft.net/bedrockdedicatedserver/bin-linux/bedrock-server-{BDS_VERSION}.zip"],
                               check=True)
            if digest(archive) != BDS_SHA256:
                raise ValueError("Unexpected BDS archive checksum")
            with zipfile.ZipFile(archive) as source:
                source.extractall(root / "bds")
            (root / "bds" / "bedrock_server").chmod(0o700)
            # side by side: one after the other, the two suites pass the job's time limit
            servers = {"bds": (["./bedrock_server"], 29132),
                       "falcon": ([str(args.falcon.resolve()), "--no-wizard"], 29134)}
            with ThreadPoolExecutor(len(servers)) as pool:
                runs = {}
                for name, (command, port) in servers.items():
                    prepare(root / name, port)
                    print(f"Running {name}", flush=True)
                    runs[name] = pool.submit(run, ["stdbuf", "-oL", "-eL", *command], root / name)
            traces = {}
            for stage, trace in runs.items():
                traces[stage] = trace.result()
            stage = "compare"
            result["cases"] = compare(traces["bds"], traces["falcon"])
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError, zipfile.BadZipFile) as exc:
        result["failure"] = f"{stage}: {exc}"
        print(result["failure"], file=sys.stderr)
    return report(result, args.output)


if __name__ == "__main__":
    sys.exit(main())
