# SPDX-License-Identifier: GPL-3.0-only
"""A run provider, not the long-running application process."""
import json
import pathlib
import sys

request = json.load(sys.stdin)
action = request.get("action")
if action == "discover":
    text = request.get("text", "")
    file = request.get("file", "")
    entries = []
    if text and file.endswith(".task.js"):
        entries.append({"id": "node-task", "name": pathlib.Path(file).name,
                        "start": 0, "end": 1, "options": {"script": file}})
    response = {"entries": entries}
elif action == "resolve":
    config = request["config"]
    options = config["options"]
    root = pathlib.Path(request["root"])
    script = pathlib.Path(options["script"])
    if not script.is_absolute():
        script = root / script
    if not script.is_file():
        response = {"error": "Task script does not exist"}
    else:
        response = {"program": options.get("node", "node"),
                    "arguments": [str(script), *config.get("arguments", [])],
                    "cwd": str(root / config.get("cwd", "."))}
else:
    response = {"choices": []}
print(json.dumps(response))
