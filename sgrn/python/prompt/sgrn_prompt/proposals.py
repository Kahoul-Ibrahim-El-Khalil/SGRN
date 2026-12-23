"""Proposal queue (SQLite). The agent can only INSERT pending rows; humans decide."""
from __future__ import annotations

import json
import sqlite3
import threading
import time
import uuid
from dataclasses import asdict, dataclass
from typing import Any

PENDING, APPROVED, REJECTED, EXPIRED, EXECUTED, FAILED = (
    "pending", "approved", "rejected", "expired", "executed", "failed")

_SCHEMA = """
CREATE TABLE IF NOT EXISTS proposals (
  id TEXT PRIMARY KEY,
  tag TEXT NOT NULL,
  value_json TEXT NOT NULL,
  reason TEXT NOT NULL,
  observed_json TEXT,
  status TEXT NOT NULL,
  created_by TEXT NOT NULL,
  created_at REAL NOT NULL,
  expires_at REAL NOT NULL,
  decided_by TEXT,
  decided_at REAL,
  result_json TEXT
);
CREATE INDEX IF NOT EXISTS proposals_status ON proposals(status, created_at);
"""


@dataclass
class Proposal:
    id: str
    tag: str
    value: Any
    reason: str
    observed: Any
    status: str
    created_by: str
    created_at: float
    expires_at: float
    decided_by: str | None
    decided_at: float | None
    result: Any

    def to_dict(self) -> dict:
        return asdict(self)


def _row(r: sqlite3.Row) -> Proposal:
    j = lambda s: json.loads(s) if s is not None else None  # noqa: E731
    return Proposal(r["id"], r["tag"], j(r["value_json"]), r["reason"], j(r["observed_json"]),
                    r["status"], r["created_by"], r["created_at"], r["expires_at"],
                    r["decided_by"], r["decided_at"], j(r["result_json"]))


class ProposalStore:
    def __init__(self, path: str, ttl_s: int):
        self._ttl = ttl_s
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, check_same_thread=False, isolation_level=None)
        self._db.row_factory = sqlite3.Row
        self._db.executescript(_SCHEMA)

    def create(self, *, tag: str, value: Any, reason: str, observed: Any, created_by: str) -> Proposal:
        now = time.time()
        pid = uuid.uuid4().hex[:12]
        with self._lock:
            self._db.execute(
                "INSERT INTO proposals(id,tag,value_json,reason,observed_json,status,created_by,"
                "created_at,expires_at) VALUES(?,?,?,?,?,?,?,?,?)",
                (pid, tag, json.dumps(value), reason, json.dumps(observed), PENDING,
                 created_by, now, now + self._ttl))
        return self.get(pid)  # type: ignore[return-value]

    def get(self, pid: str) -> Proposal | None:
        self._expire()
        r = self._db.execute("SELECT * FROM proposals WHERE id=?", (pid,)).fetchone()
        return _row(r) if r else None

    def list(self, *, status: str | None = None, created_by: str | None = None) -> list[Proposal]:
        self._expire()
        q, args = "SELECT * FROM proposals WHERE 1=1", []
        if status:
            q += " AND status=?"; args.append(status)
        if created_by:
            q += " AND created_by=?"; args.append(created_by)
        q += " ORDER BY created_at DESC LIMIT 200"
        return [_row(r) for r in self._db.execute(q, args).fetchall()]

    def claim(self, pid: str, approver: str) -> Proposal | None:
        """Atomically move pending -> approved. Returns None if not pending/expired."""
        now = time.time()
        with self._lock:
            cur = self._db.execute(
                "UPDATE proposals SET status=?, decided_by=?, decided_at=? "
                "WHERE id=? AND status=? AND expires_at>?", (APPROVED, approver, now, pid, PENDING, now))
            if cur.rowcount != 1:
                return None
        return self.get(pid)

    def reject(self, pid: str, approver: str) -> Proposal | None:
        now = time.time()
        with self._lock:
            cur = self._db.execute(
                "UPDATE proposals SET status=?, decided_by=?, decided_at=? "
                "WHERE id=? AND status=? AND expires_at>?", (REJECTED, approver, now, pid, PENDING, now))
            if cur.rowcount != 1:
                return None
        return self.get(pid)

    def finish(self, pid: str, ok: bool, result: Any) -> Proposal | None:
        with self._lock:
            self._db.execute("UPDATE proposals SET status=?, result_json=? WHERE id=? AND status=?",
                             (EXECUTED if ok else FAILED, json.dumps(result), pid, APPROVED))
        return self.get(pid)

    def _expire(self) -> None:
        with self._lock:
            self._db.execute("UPDATE proposals SET status=? WHERE status=? AND expires_at<=?",
                             (EXPIRED, PENDING, time.time()))
