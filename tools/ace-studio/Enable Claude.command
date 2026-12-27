#!/bin/bash
set -eu
cd "$(dirname "$0")"
export PATH="$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
bin="$(type -P claude || true)"
if [[ "$bin" != /* || ! -x "$bin" ]]; then
  echo "Claude Code not found. Use Open Studio.command for manual review."
  exit 1
fi
if curl -fsS --noproxy '*' --max-time 2 http://127.0.0.1:8017/ >/dev/null 2>&1; then
  echo "Close the previous interface with Control-C after any render finishes, then try again."
  exit 1
fi
echo "Allow this Claude Code executable for this session only? $bin"
echo "Calls require a separate confirmation and may count against your plan."
read -r -p "Type YES to enable, or Return to exit: " allow
[[ "$allow" == YES ]] || exit 0
export GHS_CLAUDE_BIN="$bin"
exec /bin/bash "./Open Studio.command"
