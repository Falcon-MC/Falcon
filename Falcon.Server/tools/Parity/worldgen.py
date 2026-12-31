"""Have the pinned BDS generate areas of a seed, then compare them block by block with Falcon's generators.

Two worlds of the same seed, their areas asked for in opposite orders, also tell how much BDS differs from itself: that
much is no fault of Falcon's.
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from threading import Thread
import time
import zipfile

from compare import BDS_SHA256, BDS_VERSION, PROPERTIES, digest

SEED = 12345
SIDE = 8
# a ticking area holds 100 chunks, a world 10 areas
AREAS = {
    "overworld": [(0, 0), (120, 40), (-150, 72), (256, -192), (-312, -240), (416, 312), (-520, 128), (72, -616)],
    "nether": [(0, 0)],
    "the_end": [(0, 0)],
}
DIMENSIONS = {"overworld": 0, "nether": 1, "the_end": 2}


def download(root):
    archive = root / "bds.zip"
    subprocess.run(["curl", "--http1.1", "--retry", "2", "--max-time", "90", "-fsSL", "-A", "Mozilla/5.0", "-o",
                    str(archive), "https://www.minecraft.net/bedrockdedicatedserver/bin-linux/"
                    f"bedrock-server-{BDS_VERSION}.zip"], check=True)
    if digest(archive) != BDS_SHA256:
        raise ValueError("Unexpected BDS archive checksum")
    return archive


def generate(archive, folder, areas):
    with zipfile.ZipFile(archive) as source:
        source.extractall(folder)
    (folder / "bedrock_server").chmod(0o700)
    (folder / "server.properties").write_text(PROPERTIES.replace("level-seed=12345", f"level-seed={SEED}"))
    lines = []
    with subprocess.Popen(["stdbuf", "-oL", "./bedrock_server"], cwd=folder, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                          env={**os.environ, "LD_LIBRARY_PATH": str(folder)}) as process:
        Thread(target=lambda: lines.extend(process.stdout), daemon=True).start()

        def wait(accept, seconds, start=0):
            end = time.monotonic() + seconds
            while time.monotonic() < end:
                for line in lines[start:]:
                    if accept in line:
                        return True
                if process.poll() is not None:
                    raise RuntimeError("BDS stopped")
                time.sleep(0.2)
            return False

        def send(command):
            process.stdin.write(command + "\n")
            process.stdin.flush()

        try:
            if not wait("Server started", 90):
                raise RuntimeError("BDS did not start")
            # nothing grows, melts or decays while the areas are made; liquids still flow
            send("gamerule randomtickspeed 0")
            for index, (dimension, x, z) in enumerate(areas):
                x0, z0, x1, z1 = x * 16, z * 16, x * 16 + SIDE * 16 - 1, z * 16 + SIDE * 16 - 1
                top = 319 if dimension == "overworld" else 127 if dimension == "nether" else 255
                inside = f"execute in {dimension} run "
                send(f"{inside}tickingarea add {x0} 0 {z0} {x1} 0 {z1} area{index}")
                # a whole layer only fills once every chunk is there; the change also has them saved
                for _ in range(60):
                    mark = len(lines)
                    send(f"{inside}fill {x0} {top} {z0} {x1} {top} {z1} glass replace air")
                    if wait("blocks filled", 4, mark):
                        break
                else:
                    raise RuntimeError(f"Area {index} did not load: {''.join(lines[-6:])}")
                mark = len(lines)
                send(f"{inside}fill {x0} {top} {z0} {x1} {top} {z1} air replace glass")
                wait("blocks filled", 4, mark)
                print(f"  area {index} {dimension} {x},{z}", flush=True)
            time.sleep(10)
            send("stop")
            process.wait(timeout=120)
        finally:
            if process.poll() is None:
                process.kill()
            for line in lines[-12:]:
                print("  |", line.rstrip()[:300])
    return folder / "worlds" / "Parity" / "db"




def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=Path("worldgen"))
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True)
    tool = str(args.tool.resolve())
    areas = [(dimension, x, z) for dimension, spots in AREAS.items() for x, z in spots]
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        archive = download(root)
        worlds = {}
        for name, order in (("a", areas), ("b", areas[::-1])):
            print("BDS world", name, flush=True)
            worlds[name] = generate(archive, root / name, order)
        for dimension, x, z in areas:
            for name, db in worlds.items():
                base = args.output / f"{dimension}_{x}_{z}_{name}"
                command = [tool, "--db", str(db), "--seed", str(SEED), "--dimension", str(DIMENSIONS[dimension]),
                           "--area", f"{x},{z},{x + SIDE - 1},{z + SIDE - 1}", "--json", f"{base}.json",
                           "--blocks", f"{base}.blocks", "--block-states", "--threads", "4"]
                code = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT).returncode
                if code not in (0, 2):
                    print("  tool failed on", base, code)
    return 0


if __name__ == "__main__":
    sys.exit(main())
