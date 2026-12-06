#!/usr/bin/env bash
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$ROOT_DIR/core/scripts/run_strategy.sh" "general (FAKE TLS AUTO ALT2)" foreground
