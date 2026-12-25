#!/usr/bin/env python3
"""Writes <build>/shard.ninja, whose target "shard" is one part of the objects of a configured build.

usage: shard-objects.py <build folder> <index>/<count>

Every machine works out the same parts: the objects go one by one, the heaviest first, to the part that has the least.
The weight comes from the size of the source: about four seconds of headers, and one more for each 10 kB.
"""

import json
import os
import sys


def main():
    build = sys.argv[1]
    index, count = (int(part) for part in sys.argv[2].split("/"))
    with open(os.path.join(build, "compile_commands.json"), encoding="utf-8") as file:
        commands = json.load(file)

    root = os.path.realpath(build)
    objects = {}
    for command in commands:
        output = os.path.join(command["directory"], command["output"])
        output = os.path.relpath(os.path.realpath(output), root).replace("\\", "/")
        source = os.path.join(command["directory"], command["file"])
        size = os.path.getsize(source) if os.path.exists(source) else 0
        objects[output] = 4.0 + size / 10_000

    parts = [[0.0, []] for _ in range(count)]
    for output, weight in sorted(objects.items(), key=lambda entry: (-entry[1], entry[0])):
        part = min(parts, key=lambda candidate: candidate[0])
        part[0] += weight
        part[1].append(output)

    weight, mine = parts[index - 1]
    escaped = (name.replace("$", "$$").replace(" ", "$ ").replace(":", "$:") for name in sorted(mine))
    with open(os.path.join(build, "shard.ninja"), "w", encoding="utf-8", newline="\n") as file:
        file.write("include build.ninja\nbuild shard: phony " + " $\n    ".join(escaped) + "\n")
    print(f"{len(mine)} of {len(objects)} objects, about {weight / 60:.0f} minutes of one core")


if __name__ == "__main__":
    main()
