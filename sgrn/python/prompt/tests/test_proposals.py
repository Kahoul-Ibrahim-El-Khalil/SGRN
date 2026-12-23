import time

from sgrn_prompt.proposals import ProposalStore


def test_lifecycle(tmp_path):
    st = ProposalStore(str(tmp_path / "p.db"), ttl_s=60)
    p = st.create(tag="Valve", value=1, reason="r", observed=0, created_by="user:a")
    assert p.status == "pending"
    c = st.claim(p.id, "user:b")
    assert c and c.status == "approved"
    assert st.claim(p.id, "user:c") is None  # cannot be claimed twice
    done = st.finish(p.id, True, {"ok": True})
    assert done.status == "executed" and done.result == {"ok": True}


def test_expiry_blocks_claim(tmp_path):
    st = ProposalStore(str(tmp_path / "p.db"), ttl_s=0)
    p = st.create(tag="T", value=1, reason="r", observed=None, created_by="u")
    time.sleep(0.01)
    assert st.claim(p.id, "x") is None
    assert st.get(p.id).status == "expired"


def test_reject_then_no_claim(tmp_path):
    st = ProposalStore(str(tmp_path / "p.db"), ttl_s=60)
    p = st.create(tag="T", value=1, reason="r", observed=None, created_by="u")
    assert st.reject(p.id, "x").status == "rejected"
    assert st.claim(p.id, "x") is None
