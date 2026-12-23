import json

import httpx
import pytest

from sgrn_prompt.api import create_app
from sgrn_prompt.config import Settings

TOKENS = {
    "tok-alice": {"id": 1, "email": "alice@x", "organisation": "acme", "domain": "plant1", "admin_level": 0},
    "tok-bob": {"id": 2, "email": "bob@x", "organisation": "acme", "domain": "plant1", "admin_level": 2},
}


class Upstream:
    """Records requests; per-test handlers decide responses."""

    def __init__(self):
        self.calls: list[httpx.Request] = []
        self.handlers: list = []

    def __call__(self, request: httpx.Request) -> httpx.Response:
        self.calls.append(request)
        for h in self.handlers:
            r = h(request)
            if r is not None:
                return r
        return httpx.Response(404, json={"error": "no handler"})


@pytest.fixture
def upstream():
    return Upstream()


@pytest.fixture
def settings(tmp_path):
    return Settings(identity_provider="static", static_tokens_json=json.dumps(TOKENS),
                    datastore_url="http://ds", gateway_url="http://gw",
                    proposals_db=str(tmp_path / "p.sqlite3"), vstore_path=str(tmp_path / "none.json"),
                    execution_enabled=True)


@pytest.fixture
async def client(settings, upstream):
    http = httpx.AsyncClient(transport=httpx.MockTransport(upstream))
    app = create_app(settings, http=http)
    async with app.router.lifespan_context(app):
        async with httpx.AsyncClient(transport=httpx.ASGITransport(app=app), base_url="http://t") as c:
            c.app = app  # type: ignore[attr-defined]
            yield c
    await http.aclose()


def auth(tok="tok-alice"):
    return {"Authorization": f"Bearer {tok}"}
