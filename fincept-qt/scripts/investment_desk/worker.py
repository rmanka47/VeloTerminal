"""Profile-local bridge for Velo's native investment desk. Requests travel on stdin."""

import argparse
import json
from pathlib import Path
import sqlite3
import sys

# Also works with the Windows embeddable runtime's isolated sys.path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

REPLAY = {
    "replay_fixture",
    "replay_import",
    "replay_runs",
    "replay_open",
    "replay_export",
    "replay_export_request",
}
EXECUTION = {
    "exec_state",
    "exec_records",
    "exec_reconcile",
    "exec_quote",
    "exec_preview",
    "exec_submit",
    "exec_cancel",
    "exec_advance",
    "exec_limits",
    "exec_disconnect",
}
JOURNAL = {"journal_state", "journal_save", "journal_export"}


def invoke(db_path, request):
    if not isinstance(request, dict):
        raise ValueError("Choose a desk operation.")
    action = request.get("action")
    args = request.get("args", {})
    if not isinstance(args, dict) or not isinstance(action, str):
        raise ValueError("Invalid desk request.")
    if "_broker" in args and (action not in EXECUTION or args.get("mode") != "LIVE"):
        raise ValueError("Broker credentials can only be used for the live broker connection.")
    if action in REPLAY:
        import replay as handler
    elif action in EXECUTION:
        import execution as handler
    elif action in JOURNAL:
        import journal as handler
    else:
        raise ValueError("Unsupported desk operation.")
    db_path.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(db_path, timeout=8, isolation_level=None)
    db.row_factory = sqlite3.Row
    try:
        db.execute("PRAGMA foreign_keys=ON")
        db.execute("PRAGMA journal_mode=WAL")
        return handler.dispatch(db, action, args)
    finally:
        db.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--db", required=True, type=Path)
    db_path = parser.parse_args().db
    private = []
    try:
        payload = sys.stdin.buffer.read(128 * 1024 + 1)
        if len(payload) > 128 * 1024:
            raise ValueError("Desk request exceeds 128 KiB. Use the file importer for a dataset.")
        request = json.loads(payload)
        if isinstance(request, dict) and isinstance(request.get("args"), dict):
            credentials = request["args"].get("_broker")
            if isinstance(credentials, dict):
                private = [str(credentials[k]) for k in ("key", "secret") if credentials.get(k)]
        result = invoke(db_path, request)
        output = json.dumps(result, allow_nan=False, ensure_ascii=True)
        if any(secret in output for secret in private):
            output = json.dumps({"error": "The private broker response could not be displayed."})
    except (ValueError, OSError, sqlite3.Error, KeyError) as exc:
        message = str(exc)[:600]
        if any(secret in message for secret in private):
            message = "The broker request could not be processed."
        output = json.dumps({"error": message})
    except Exception:
        output = json.dumps({"error": "The desk operation could not be completed. Reopen the saved records."})
    print(output)


if __name__ == "__main__":
    main()
