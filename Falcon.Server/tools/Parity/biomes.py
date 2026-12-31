"""Lab: have BDS send its biome definitions to a client and keep the packet, with the order its rule files are listed in."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from threading import Thread
import time
import zipfile

from compare import PROPERTIES
from worldgen import download

out = Path("biomes")
out.mkdir(exist_ok=True)
probe = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    archive = download(root)
    for name in ("a", "b"):
        folder = root / name
        with zipfile.ZipFile(archive) as source:
            source.extractall(folder)
            (out / "archive.txt").write_text("\n".join(source.namelist()))
        (folder / "bedrock_server").chmod(0o700)
        settings = PROPERTIES.replace("online-mode=true", "online-mode=false").replace("allow-list=true", "allow-list=false")
        settings += "client-side-chunk-generation-enabled=true\n"
        (folder / "server.properties").write_text(settings)
        lines = []
        with subprocess.Popen(["stdbuf", "-oL", "./bedrock_server"], cwd=folder, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                              env={**os.environ, "LD_LIBRARY_PATH": str(folder)}) as process:
            Thread(target=lambda: lines.extend(process.stdout), daemon=True).start()
            for _ in range(300):
                if any("Server started" in line for line in lines):
                    break
                time.sleep(0.3)
            time.sleep(3)
            subprocess.run([probe, "127.0.0.1:29132", str(out / f"{name}.bin")], timeout=90)
            process.stdin.write("stop\n")
            process.stdin.flush()
            try:
                process.wait(timeout=60)
            except subprocess.TimeoutExpired:
                process.kill()
        print("".join(lines[-12:]))
        listing = [str(Path(at).relative_to(folder) / entry) for at, _, entries in os.walk(folder)
                   for entry in entries if "feature_rules" in at]
        (out / f"{name}-listing.txt").write_text("\n".join(listing))
