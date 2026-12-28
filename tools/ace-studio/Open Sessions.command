#!/bin/bash
# Opens the multitrack Sessions page. Starts the light ACE-Step server and the studio if they aren't running.
cd "$(dirname "$0")" || exit 1
export PATH="$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
up() { curl -fsS --noproxy '*' --max-time 3 "$1" >/dev/null 2>&1; }
page="http://127.0.0.1:8017/session"
show() { if [[ -d /Applications/Comet.app ]]; then open -a Comet "$page"; else open "$page"; fi; }
if ! up http://127.0.0.1:8001/health; then
  for path in /Volumes/*/AI/'Start ACE-Step API (light).command' /Volumes/*/AI/'Start ACE-Step API.command'; do
    if [[ -f "$path" ]]; then echo "Starting ACE-Step from the external drive. Leave its window open."; open "$path"; break; fi
  done
fi
if up "$page"; then show; exit 0; fi
if up http://127.0.0.1:8017/; then echo "An older ACE Studio is open. Close its Terminal window, then run this again."; read -r _; exit 1; fi
( for _ in {1..40}; do if up "$page"; then show; break; fi; sleep 0.25; done ) &
GHS_NO_BROWSER=1 python3 studio.py || { echo "Couldn't start. Check that Python 3.9 or newer is installed."; read -r _; }
