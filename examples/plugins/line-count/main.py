# SPDX-License-Identifier: GPL-3.0-only
import json
import sys

request = json.loads(sys.stdin.buffer.readline())
if request["command"] != "count":
    raise ValueError("Unknown command")
lines = len(request["selection"].splitlines())
response = {"message": f"选中了 {lines} 行"}
sys.stdout.buffer.write(json.dumps(response, ensure_ascii=False).encode("utf-8") + b"\n")
