"""Persistent conversation threads and run traces (SQLite)."""
from __future__ import annotations

import json
import sqlite3
import threading
import time
import uuid
from typing import Any

_SCHEMA = """
CREATE TABLE IF NOT EXISTS threads (
  id TEXT PRIMARY KEY,
  owner TEXT NOT NULL,
  title TEXT NOT NULL,
  profile TEXT NOT NULL,
  created_at REAL NOT NULL,
  updated_at REAL NOT NULL
);
CREATE INDEX IF NOT EXISTS threads_owner_updated ON threads(owner, updated_at DESC);

CREATE TABLE IF NOT EXISTS messages (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  thread_id TEXT NOT NULL,
  role TEXT NOT NULL,
  content TEXT NOT NULL,
  trace_id TEXT,
  created_at REAL NOT NULL,
  FOREIGN KEY(thread_id) REFERENCES threads(id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS messages_thread ON messages(thread_id, id);

CREATE TABLE IF NOT EXISTS traces (
  id TEXT PRIMARY KEY,
  thread_id TEXT NOT NULL,
  owner TEXT NOT NULL,
  profile TEXT NOT NULL,
  model TEXT NOT NULL,
  provider TEXT NOT NULL,
  status TEXT NOT NULL,
  started_at REAL NOT NULL,
  finished_at REAL,
  duration_ms REAL,
  tool_calls_json TEXT NOT NULL,
  proposal_ids_json TEXT NOT NULL,
  error TEXT
);
CREATE INDEX IF NOT EXISTS traces_owner_started ON traces(owner, started_at DESC);
CREATE INDEX IF NOT EXISTS traces_thread ON traces(thread_id, started_at DESC);
"""


def _j(t_raw: str | None, t_default: Any) -> Any:
    if t_raw is None:
        return t_default
    try:
        return json.loads(t_raw)
    except ValueError:
        return t_default


class HarnessStore:
    def __init__(self, path: str):
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, check_same_thread=False, isolation_level=None)
        self._db.row_factory = sqlite3.Row
        self._db.execute("PRAGMA foreign_keys = ON")
        self._db.executescript(_SCHEMA)

    def ensure_thread(self, *, thread_id: str | None, owner: str, profile: str, title_hint: str) -> str:
        now = time.time()
        with self._lock:
            if thread_id:
                row = self._db.execute("SELECT id, owner FROM threads WHERE id=?", (thread_id,)).fetchone()
                if row:
                    if row["owner"] != owner:
                        raise PermissionError("thread belongs to another user")
                    self._db.execute("UPDATE threads SET updated_at=? WHERE id=?", (now, thread_id))
                    return thread_id
            tid = thread_id or uuid.uuid4().hex[:16]
            title = (title_hint.strip().replace("\n", " ")[:80]) or "New conversation"
            self._db.execute(
                "INSERT INTO threads(id,owner,title,profile,created_at,updated_at) VALUES(?,?,?,?,?,?)",
                (tid, owner, title, profile, now, now),
            )
            return tid

    def append_message(self, *, thread_id: str, role: str, content: str, trace_id: str | None = None) -> None:
        now = time.time()
        with self._lock:
            self._db.execute(
                "INSERT INTO messages(thread_id,role,content,trace_id,created_at) VALUES(?,?,?,?,?)",
                (thread_id, role, content, trace_id, now),
            )
            self._db.execute("UPDATE threads SET updated_at=? WHERE id=?", (now, thread_id))

    def list_threads(self, *, owner: str, include_all: bool = False, limit: int = 50) -> list[dict]:
        lim = max(1, min(200, limit))
        if include_all:
            rows = self._db.execute(
                "SELECT * FROM threads ORDER BY updated_at DESC LIMIT ?", (lim,)
            ).fetchall()
        else:
            rows = self._db.execute(
                "SELECT * FROM threads WHERE owner=? ORDER BY updated_at DESC LIMIT ?", (owner, lim)
            ).fetchall()
        return [dict(r) for r in rows]

    def get_thread(self, thread_id: str) -> dict | None:
        t = self._db.execute("SELECT * FROM threads WHERE id=?", (thread_id,)).fetchone()
        if not t:
            return None
        msgs = self._db.execute(
            "SELECT id, role, content, trace_id, created_at FROM messages WHERE thread_id=? ORDER BY id ASC",
            (thread_id,),
        ).fetchall()
        out = dict(t)
        out["messages"] = [dict(m) for m in msgs]
        return out

    def start_trace(self, *, thread_id: str, owner: str, profile: str, model: str, provider: str) -> str:
        trace_id = uuid.uuid4().hex[:16]
        now = time.time()
        with self._lock:
            self._db.execute(
                "INSERT INTO traces(id,thread_id,owner,profile,model,provider,status,started_at,"
                "tool_calls_json,proposal_ids_json) VALUES(?,?,?,?,?,?,?,?,?,?)",
                (trace_id, thread_id, owner, profile, model, provider, "running", now, "[]", "[]"),
            )
        return trace_id

    def finish_trace(
        self,
        trace_id: str,
        *,
        status: str,
        tool_calls: list[dict],
        proposal_ids: list[str],
        error: str | None = None,
    ) -> None:
        now = time.time()
        with self._lock:
            row = self._db.execute("SELECT started_at FROM traces WHERE id=?", (trace_id,)).fetchone()
            duration_ms = round((now - row["started_at"]) * 1000.0, 2) if row else None
            self._db.execute(
                "UPDATE traces SET status=?, finished_at=?, duration_ms=?, tool_calls_json=?, "
                "proposal_ids_json=?, error=? WHERE id=?",
                (status, now, duration_ms, json.dumps(tool_calls, default=str),
                 json.dumps(proposal_ids), error, trace_id),
            )

    def list_traces(self, *, owner: str, include_all: bool = False, thread_id: str | None = None,
                    limit: int = 50) -> list[dict]:
        lim = max(1, min(200, limit))
        q, args = "SELECT * FROM traces WHERE 1=1", []
        if not include_all:
            q += " AND owner=?"
            args.append(owner)
        if thread_id:
            q += " AND thread_id=?"
            args.append(thread_id)
        q += " ORDER BY started_at DESC LIMIT ?"
        args.append(lim)
        rows = self._db.execute(q, args).fetchall()
        return [self._rowTrace(r) for r in rows]

    def get_trace(self, trace_id: str) -> dict | None:
        r = self._db.execute("SELECT * FROM traces WHERE id=?", (trace_id,)).fetchone()
        return self._rowTrace(r) if r else None

    @staticmethod
    def _rowTrace(t_r: sqlite3.Row) -> dict:
        d = dict(t_r)
        d["tool_calls"] = _j(d.pop("tool_calls_json", None), [])
        d["proposal_ids"] = _j(d.pop("proposal_ids_json", None), [])
        return d
