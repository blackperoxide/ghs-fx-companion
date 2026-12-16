#!/bin/bash
# Use the user's existing API launcher so the model cache stays on their drive.
cd "$(dirname "$0")" || exit 1
export PATH="$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"
api="http://127.0.0.1:8001/health"
gui="http://127.0.0.1:8017/"
if ! curl -fsS --noproxy '*' --max-time 3 "$api" >/dev/null 2>&1; then
  launcher="${GHS_ACE_LAUNCHER:-}"
  if [[ -z "$launcher" ]]; then
    for path in /Volumes/*/AI/'Start ACE-Step API.command' "$HOME/AI/Start ACE-Step API.command"; do
      if [[ -f "$path" ]]; then launcher="$path"; break; fi
    done
  fi
  if [[ ! -f "$launcher" ]]; then
    launcher=$(osascript -e 'POSIX path of (choose file with prompt "Choose your existing Start ACE-Step API.command. Cancel to open the controls only.")') || launcher=""
  fi
  if [[ -f "$launcher" && "$(basename "$launcher")" == "Start ACE-Step API.command" ]]; then
    echo "API unavailable. Your existing server launcher is at $launcher"
    read -r -p "Press Return to start it, or type skip for the interface only: " answer
    if [[ -z "$answer" ]]; then
      open "$launcher"
      echo "Waiting for the server. If it is still loading, use Retry in Studio."
      for i in {1..30}; do
        if curl -fsS --noproxy '*' --max-time 2 "$api" >/dev/null 2>&1; then break; fi
        sleep 1
      done
    fi
  fi
fi
if curl -fsS --noproxy '*' --max-time 3 "$gui" 2>/dev/null | grep -q 'ACE Studio · GHS'; then
  open "$gui"
  exit 0
fi
python=python3
"$python" studio.py || { echo "Check Python 3.9+ and whether port 8017 is in use."; read -r _; }
