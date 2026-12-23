#!/usr/bin/env python3
"""Deterministic preflight and live plant-slice runner.

The service-dependent phases are deliberately explicit: missing platform
services produce a failed report instead of silently substituting local data.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def check_local() -> list[str]:
    questions = json.loads((ROOT / "questions.json").read_text())
    docs = list((ROOT / "corpus").glob("*.md"))
    assert len(docs) == 6, f"expected six plant documents, found {len(docs)}"
    assert (ROOT / "corpus/restricted/restricted_marker.md").is_file()
    assert len(questions) == 10 and sum("tool" in q for q in questions) == 2
    for q in questions[:8]:
        assert (ROOT / "corpus" / q["expected_source"]).is_file()
    gateway = json.loads((ROOT / "gateway/gateway.json").read_text())
    assert gateway["identity"]["provider"] == "datastore"
    assert gateway["identity"]["unreachable_policy"] == "deny"
    assert "${SGRN_GATEWAY_WEBHOOK_SECRET}" in gateway["identity"]["webhook_secret"]
    return ["corpus: six plant documents plus restricted fixture", "gateway: datastore identity and deny-on-unreachable", "questions: eight document and two live-state checks"]


def live_check(out: Path, llm: bool) -> dict:
    """Run the service-backed deterministic slice.

    The opt-in environment flag keeps repository checks usable before the
    platform is installed; CI or a developer with `sgrn start` sets
    SGRN_PLANT_SLICE_LIVE=1 to exercise the real APIs.
    """
    try:
        import httpx
    except ImportError as exc:
        raise RuntimeError("live checks require the prompt package dependencies (missing httpx)") from exc

    base = os.getenv("SGRN_PLANT_SLICE_DATASTORE_URL", "http://127.0.0.1:5000").rstrip("/")
    platform_url = os.getenv("SGRN_PLANT_SLICE_PLATFORM_URL", "http://127.0.0.1:8098").rstrip("/")
    prompt_url = os.getenv("SGRN_PLANT_SLICE_PROMPT_URL", "http://127.0.0.1:8099").rstrip("/")
    gateway_url = os.getenv("SGRN_PLANT_SLICE_GATEWAY_URL", "http://127.0.0.1:8000").rstrip("/")
    admin_email = os.getenv("SGRN_PLANT_SLICE_ADMIN_EMAIL", "admin@local.com")
    admin_password = os.getenv("SGRN_PLANT_SLICE_ADMIN_PASSWORD", "adminroot")
    organisation = os.getenv("SGRN_PLANT_SLICE_ORGANISATION", "CIC-Moulins Guelma")
    alice_password = os.getenv("SGRN_PLANT_SLICE_ALICE_PASSWORD", "alice-plant-slice")
    bob_password = os.getenv("SGRN_PLANT_SLICE_BOB_PASSWORD", "bob-plant-slice")
    alice_domain = os.getenv("SGRN_PLANT_SLICE_ALICE_DOMAIN", "production")
    bob_domain = os.getenv("SGRN_PLANT_SLICE_BOB_DOMAIN", "maintenance")
    checks: list[str] = []
    with httpx.Client(timeout=20.0) as client:
        admin = client.post(f"{base}/api/v1/auth/user/signin", json={"email": admin_email, "password": admin_password})
        admin.raise_for_status()
        admin_token = admin.json()["token"]

        health = client.get(f"{platform_url}/api/v1/health", headers={"Authorization": f"Bearer {admin_token}"})
        health.raise_for_status()
        if health.json().get("status") != "ok":
            raise RuntimeError(f"platform health is degraded: {health.text[:500]}")
        checks.append("platform health: ok")

        def ensure_user(email: str, first: str, domain: str, password: str) -> str:
            sign = client.post(f"{base}/api/v1/auth/user/signin", json={"email": email, "password": password})
            if sign.status_code == 200:
                return sign.json()["token"]
            created = client.post(f"{base}/api/v1/admin/users/register", headers={"Authorization": f"Bearer {admin_token}"}, json={
                "first_name": first, "family_name": "PlantSlice", "email": email, "password": password,
                "organisation": organisation, "domain": domain, "role": "user", "status": "active"})
            if created.status_code not in (200, 201, 409):
                raise RuntimeError(f"cannot provision {email}: {created.status_code} {created.text[:500]}")
            sign = client.post(f"{base}/api/v1/auth/user/signin", json={"email": email, "password": password})
            sign.raise_for_status()
            return sign.json()["token"]

        alice = ensure_user("alice@plant-slice.local", "Alice", alice_domain, alice_password)
        bob = ensure_user("bob@plant-slice.local", "Bob", bob_domain, bob_password)
        alice_claims = client.get(f"{base}/api/v1/auth/introspect", headers={"Authorization": f"Bearer {alice}"}).json()
        bob_claims = client.get(f"{base}/api/v1/auth/introspect", headers={"Authorization": f"Bearer {bob}"}).json()
        if alice_claims.get("domain") != alice_domain or bob_claims.get("domain") != bob_domain:
            raise RuntimeError(f"unexpected claims: Alice={alice_claims}, Bob={bob_claims}")
        checks.append("Alice/Bob sign-in and introspection claims: pass")

        anon_twin = client.get(f"{gateway_url}/data/SafetySystems")
        bob_twin = client.get(f"{gateway_url}/data/SafetySystems", headers={"Authorization": f"Bearer {bob}"})
        alice_twin = client.get(f"{gateway_url}/data/SafetySystems", headers={"Authorization": f"Bearer {alice}"})
        if anon_twin.status_code < 400 or bob_twin.status_code < 400 or alice_twin.status_code >= 400:
            raise RuntimeError(f"gateway ACL mismatch: anonymous={anon_twin.status_code}, Bob={bob_twin.status_code}, Alice={alice_twin.status_code}")
        checks.append("gateway /data/SafetySystems ACL: pass")

        def upload(token: str, path: str, filename: str, body: bytes) -> None:
            response = client.post(f"{base}/api/v1/storage/files", params={"path": path, "scope": "domain"},
                                   headers={"Authorization": f"Bearer {token}"}, files={"file": (filename, body, "text/markdown")})
            response.raise_for_status()

        for source in (ROOT / "corpus").glob("*.md"):
            upload(alice, f"/domains/{alice_domain}", source.name, source.read_bytes())
        restricted = ROOT / "corpus/restricted/restricted_marker.md"
        upload(bob, f"/domains/{bob_domain}", restricted.name, restricted.read_bytes())
        checks.append("corpus upload through /api/v1/storage/files: pass")

        pending = client.post(f"{base}/api/v1/indexing/pending", headers={"Authorization": f"Bearer {admin_token}"}, json={"organisation": organisation})
        pending.raise_for_status()
        checks.append("indexing pending trigger: pass")

        prompt_health = client.get(f"{prompt_url}/v1/health", headers={"Authorization": f"Bearer {alice}"})
        prompt_health.raise_for_status()
        if prompt_health.json().get("execution_enabled") is not False:
            raise RuntimeError("prompt execution_enabled is not false")
        checks.append("prompt execution kill switch: false")

        search = client.post(f"{prompt_url}/v1/knowledge/search", headers={"Authorization": f"Bearer {alice}"}, json={"query": "flare", "limit": 20})
        search.raise_for_status()
        bob_search = client.post(f"{prompt_url}/v1/knowledge/search", headers={"Authorization": f"Bearer {bob}"}, json={"query": "PLANT_SLICE_RESTRICTED_MARKER_7F2A", "limit": 20})
        bob_search.raise_for_status()
        if "PLANT_SLICE_RESTRICTED_MARKER" in json.dumps(bob_search.json()):
            raise RuntimeError("Bob retrieved the restricted marker")
        checks.append("semantic per-user search ACL: pass")

        if llm:
            raise RuntimeError("LLM scoring requires the live semantic worker and model; configure and run it explicitly")
    return {"checks": checks, "hardware": platform.platform(), "model": os.getenv("SGRN_PROMPT_LLM_MODEL", "qwen3:8b")}


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--check", action="store_true")
    p.add_argument("--llm", action="store_true")
    p.add_argument("--out", default=str(ROOT / "out"))
    args = p.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    report = {"mode": "llm" if args.llm else "check", "checks": [], "status": "failed", "started_at": time.time(),
              "rotation_required": ["legacy gas-processing cloud-sync public/private pair if ever used outside local development",
                                     "legacy nuclear cloud-sync public/private pair if ever used outside local development"]}
    try:
        report["checks"] = check_local()
        if not args.check and not args.llm:
            raise RuntimeError("choose --check or --llm")
        if args.llm or os.getenv("SGRN_PLANT_SLICE_LIVE") == "1":
            report.update(live_check(out, args.llm))
        report["status"] = "passed"
    except Exception as exc:
        report["error"] = str(exc)
    report["duration_s"] = round(time.time() - report["started_at"], 3)
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")
    details = "\n".join(f"- {x}" for x in report["checks"])
    rotations = "\n".join(f"- {x}" for x in report["rotation_required"])
    extra = ""
    if "model" in report:
        extra += f"\nModel: `{report['model']}`\nHardware: `{report.get('hardware', 'unknown')}`\n"
    (out / "report.md").write_text("# Plant slice report\n\n" + details + extra +
                                   f"\nDuration: {report['duration_s']} s\n\nStatus: **{report['status']}**\n\n"
                                   "## Rotation list\n" + rotations + "\n" +
                                   (f"\nError: {report['error']}\n" if "error" in report else ""))
    print(json.dumps(report, indent=2))
    return 0 if report["status"] == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
