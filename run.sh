#!/bin/bash
set -euo pipefail
project=$(cd "$(dirname "$0")" && pwd)
exec "$project/tools/open-latest.sh" "${1:-$project}"
