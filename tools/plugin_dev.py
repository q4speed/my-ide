"""Local discovery and command runner for trusted development plugins."""
# SPDX-License-Identifier: GPL-3.0-only
import argparse
import json
from pathlib import Path
import subprocess
import sys


def discover(root):
    commands = {}
    for manifest in sorted(root.glob("*/plugin.json")):
        data = json.loads(manifest.read_text(encoding="utf-8"))
        if data["apiVersion"] != 1:
            raise ValueError(f"{manifest}: unsupported API version")
        for command in data["commands"]:
            key = f'{data["id"]}/{command["id"]}'
            if key in commands:
                raise ValueError(f"Duplicate command: {key}")
            commands[key] = (manifest.parent, data, command)
    return commands


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("command", nargs="?")
    parser.add_argument("--selection", default="")
    args = parser.parse_args()
    commands = discover(args.directory)
    if args.command is None:
        for key, (_, _, command) in commands.items():
            print(key, command["title"])
        return
    if args.command not in commands:
        parser.error("Unknown command")
    folder, data, command = commands[args.command]
    runtime = data["runtime"]
    executable = sys.executable if runtime == "python3" else runtime
    request = {"command": command["id"], "selection": args.selection}
    result = subprocess.run(
        [executable, data["entry"]], cwd=folder,
        input=json.dumps(request) + "\n", capture_output=True,
        encoding="utf-8", timeout=10,
    )
    if result.stderr:
        print(result.stderr, file=sys.stderr, end="")
    result.check_returncode()
    print(json.loads(result.stdout)["message"])


if __name__ == "__main__":
    main()
