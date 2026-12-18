"""Local studio planning, single-use research reservations and optional Claude Code."""
import hashlib
import json
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import tempfile
import threading

claude_lock = threading.Lock()


def amount(value):
    # Integer thousandths avoid rounding across repeated reconciliations.
    if not isinstance(value, str) or not re.fullmatch(r'[0-9]{1,8}(?:\.[0-9]{1,3})?', value):
        raise ValueError("Enter nonnegative credits with up to three decimal places.")
    whole, _, decimal = value.partition('.')
    return int(whole)*1000 + int(decimal.ljust(3, '0'))


def budget(root, data):
    """No provider calls. One outstanding quote across browser tabs and restarts."""
    db = sqlite3.connect(root / 'producer.sqlite3')
    try:
        with db:
            db.execute('BEGIN IMMEDIATE')
            db.execute('CREATE TABLE IF NOT EXISTS limits (id INTEGER PRIMARY KEY, cap INTEGER)')
            db.execute('INSERT OR IGNORE INTO limits VALUES (1,0)')
            db.execute('''CREATE TABLE IF NOT EXISTS tickets
                        (id INTEGER PRIMARY KEY, digest TEXT, reserved INTEGER, actual INTEGER,
                         created TEXT DEFAULT CURRENT_TIMESTAMP)''')
            cap = db.execute('SELECT cap FROM limits WHERE id=1').fetchone()[0]
            spent = db.execute('SELECT COALESCE(SUM(actual),0) FROM tickets').fetchone()[0]
            pending = db.execute('SELECT id,reserved FROM tickets WHERE actual IS NULL').fetchone()
            action = data.get('action','status')
            if action == 'limit':
                cap = amount(data.get('amount'))
                db.execute('UPDATE limits SET cap=? WHERE id=1',(cap,))
            elif action == 'reserve':
                cost = amount(data.get('amount'))
                query = data.get('query')
                if not isinstance(query,str) or not query.strip() or len(query)>800:
                    raise ValueError("Enter a focused research question.")
                digest = hashlib.sha256(' '.join(query.casefold().split()).encode()).hexdigest()
                if pending:
                    raise ValueError("Reconcile the open reservation first.")
                if cost <= 0 or spent+cost > cap:
                    raise ValueError("Outside your local credit budget. No request sent.")
                if db.execute('SELECT 1 FROM tickets WHERE digest=? AND actual>0',(digest,)).fetchone():
                    raise ValueError("Already researched. Reuse the answer or refine the question.")
                cur = db.execute('INSERT INTO tickets(digest,reserved) VALUES (?,?)',(digest,cost))
                pending = (cur.lastrowid,cost)
            elif action == 'settle':
                if not pending or data.get('id') != pending[0]:
                    raise ValueError("Reservation changed. Refresh the ledger.")
                actual = amount(data.get('amount'))
                db.execute('UPDATE tickets SET actual=? WHERE id=?',(actual,pending[0]))
                spent += actual
                pending = None
            elif action != 'status':
                raise ValueError("Unknown ledger action.")
            return dict(cap=cap/1000,spent=spent/1000,pending=pending[0] if pending else None,
                        held=pending[1]/1000 if pending else 0,
                        available=(cap-spent-(pending[1] if pending else 0))/1000)
    finally:
        db.close()


def executable():
    path = Path(os.getenv('GHS_CLAUDE_BIN',''))
    return str(path) if path.is_absolute() and path.is_file() and os.access(path,os.X_OK) else None


def advise(data):
    binary = executable()
    if not binary or data.get('approved') is not True:
        raise ValueError("Use manual handoff or enable and approve Claude Code.")
    brief = data.get('brief')
    if not isinstance(brief,str) or not 1 <= len(brief.strip()) <= 5000:
        raise ValueError("Check the planning brief.")
    if not claude_lock.acquire(blocking=False):
        raise ValueError("A planning request is already running.")
    try:
        # Keep API secrets, ACE settings and provider overrides out of the child.
        env = {k:os.environ[k] for k in ('HOME','PATH','USER','LANG','TMPDIR') if k in os.environ}
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run([binary,'-p','--restricted','--tools','','--strict-mcp-config',
                '--disallowedTools','mcp__*','--max-turns','1','--no-session-persistence',
                '--output-format','text'],input=brief,encoding='utf-8',cwd=folder,env=env,
                stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=90,check=True)
        answer=result.stdout.strip()
        if not answer or len(answer)>3000:
            raise ValueError("No usable direction returned. Review manually before retrying.")
        return {'direction':answer}
    except (OSError,subprocess.SubprocessError,UnicodeError):
        raise ValueError("Claude did not finish. Check CLI version and login. Usage may apply. No retry sent.") from None
    finally:
        claude_lock.release()
