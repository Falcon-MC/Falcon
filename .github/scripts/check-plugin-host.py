"""Compare the pinned PluginAPI with the C table and Wasm imports registered by Falcon."""

from collections import Counter
from pathlib import Path
import re
import sys


def read(path):
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", path.read_text(encoding="utf-8"), flags=re.S)


def check(label, expected, actual):
    missing = expected - actual
    extra = actual - expected
    for name in sorted(missing):
        print(f"{label}: missing {name}")
    for name in sorted(extra):
        print(f"{label}: unexpected or repeated {name}")
    if not expected:
        print(f"{label}: no declarations found")
    return bool(expected) and not missing and not extra


def main():
    api = Path(sys.argv[1])
    server = Path("Falcon.Server")
    src = server / "src/Falcon/Plugin"
    table = read(api / "native/include/falcon/falcon_api.h").split("typedef struct FalconServerApi {")[1]
    declared = Counter(re.findall(r"\(\*(\w+)\)\s*\(", table.split("} FalconServerApi;")[0]))
    cpp = "\n".join(read(p) for p in src.glob("*.cpp"))
    assigned = Counter(re.findall(r"\bapi\.(\w+)\s*=(?!=)", cpp))
    for field in ("size", "versionMajor", "versionMinor"):
        assigned.pop(field, None)
    ok = check("FalconServerApi", declared, assigned)

    wit = read(api / "wasm/falcon.wit")
    package = re.search(r"package falcon:plugin@([\d.]+);", wit).group(1)
    header = read(server / "include/Falcon/Plugin/WasmPlugin.h")
    if not re.search(r'PACKAGE_VERSIONS\[\]\s*=\s*\{\s*"' + re.escape(package) + '"', header):
        print(f"Wasm host does not target {package}")
        ok = False

    imports = set(re.findall(r"\bimport ([\w-]+);", wit))
    parts = re.split(r"\b(?:interface|world) ([\w-]+)\s*\{", wit)
    expected = Counter()
    for interface, body in zip(parts[1::2], parts[2::2]):
        if interface in imports:
            expected.update((interface, name) for name in re.findall(r"([\w-]+):\s*func\(", body))
            expected.update((interface, "[resource-drop]" + name) for name in re.findall(r"\bresource ([\w-]+);", body))
    host = read(src / "WasmImports.cpp") + read(src / "WasmHost.cpp")
    registered = Counter(re.findall(r'\{\s*"([\w-]+)",\s*"([\w\[\]-]+)",\s*"[iIfFdD:]*"', host))
    ok &= check("Wasm host", expected, registered)
    print(f"PluginAPI {package}: checked {len(declared)} C functions and {len(expected)} Wasm imports")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
