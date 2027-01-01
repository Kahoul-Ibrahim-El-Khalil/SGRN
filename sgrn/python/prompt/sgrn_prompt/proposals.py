"""Proposal queue (SQLite). The agent can only INSERT pending rows; humans decide."""
from __future__ import annotations

import json
import sqlite3
import threading
import time
import uuid
from dataclasses import asdict, dataclass
from typing import Any

PENDING, APPROVED, REJECTED, EXPIRED, EXECUTED, FAILED, ROLLED_BACK = (
    "pending", "approved", "rejected", "expired", "executed", "failed", "rolled_back")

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
  result_json TEXT,
  validation_json TEXT,
  pre_value_json TEXT,
  rolled_back_by TEXT,
  rolled_back_at REAL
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
    validation: Any = None
    pre_value: Any = None
    rolled_back_by: str | None = None
    rolled_back_at: float | None = None

    def to_dict(self) -> dict:
        return asdict(self)


def _row(t_r: sqlite3.Row) -> Proposal:
    j = lambda s: json.loads(s) if s is not None else None  # noqa: E731
    keys = t_r.keys()
    return Proposal(
        t_r["id"], t_r["tag"], j(t_r["value_json"]), t_r["reason"], j(t_r["observed_json"]),
        t_r["status"], t_r["created_by"], t_r["created_at"], t_r["expires_at"],
        t_r["decided_by"], t_r["decided_at"], j(t_r["result_json"]),
        j(t_r["validation_json"]) if "validation_json" in keys else None,
        j(t_r["pre_value_json"]) if "pre_value_json" in keys else None,
        t_r["rolled_back_by"] if "rolled_back_by" in keys else None,
        t_r["rolled_back_at"] if "rolled_back_at" in keys else None,
    )


class ProposalStore:
    def __init__(self, path: str, ttl_s: int):
        self._ttl = ttl_s
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, check_same_thread=False, isolation_level=None)
        self._db.row_factory = sqlite3.Row
        self._db.executescript(_SCHEMA)
        self._migrate()

    def _migrate(self) -> None:
        existing = {r["name"] for r in self._db.execute("PRAGMA table_info(proposals)").fetchall()}
        for col, ctype in (
            ("validation_json", "TEXT"),
            ("pre_value_json", "TEXT"),
            ("rolled_back_by", "TEXT"),
            ("rolled_back_at", "REAL"),
        ):
            if col not in existing:
                self._db.execute(f"ALTER TABLE proposals ADD COLUMN {col} {ctype}")

    def create(
        self,
        *,
        tag: str,
        value: Any,
        reason: str,
        observed: Any,
        created_by: str,
        validation: Any = None,
        pre_value: Any = None,
    ) -> Proposal:
        now = time.time()
        pid = uuid.uuid4().hex[:12]
        with self._lock:
            self._db.execute(
                "INSERT INTO proposals(id,tag,value_json,reason,observed_json,status,created_by,"
                "created_at,expires_at,validation_json,pre_value_json) VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                (pid, tag, json.dumps(value), reason, json.dumps(observed), PENDING,
                 created_by, now, now + self._ttl,
                 json.dumps(validation) if validation is not None else None,
                 json.dumps(pre_value) if pre_value is not None else None))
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

    def mark_rolled_back(self, pid: str, actor: str, result: Any) -> Proposal | None:
        now = time.time()
        with self._lock:
            cur = self._db.execute(
                "UPDATE proposals SET status=?, rolled_back_by=?, rolled_back_at=?, result_json=? "
                "WHERE id=? AND status=?",
                (ROLLED_BACK, actor, now, json.dumps(result), pid, EXECUTED),
            )
            if cur.rowcount != 1:
                return None
        return self.get(pid)

    def _expire(self) -> None:
        with self._lock:
            self._db.execute("UPDATE proposals SET status=? WHERE status=? AND expires_at<=?",
                             (EXPIRED, PENDING, time.time()))
