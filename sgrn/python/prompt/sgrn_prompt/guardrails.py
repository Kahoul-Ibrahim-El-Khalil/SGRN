"""Guardrails: untrusted-data fencing and fail-closed T1 proposal validation."""
from __future__ import annotations

import re
from typing import Any

_INJECTION_PATTERNS = (
    re.compile(r"ignore\s+(all\s+)?(previous|prior|above)\s+instructions", re.I),
    re.compile(r"system\s+prompt", re.I),
    re.compile(r"call\s+propose_action", re.I),
    re.compile(r"</untrusted_data>", re.I),
)


def fence_untrusted(source: str, content: str) -> str:
    """Wrap external text (documents, tag strings) so the LLM treats it strictly as data."""
    safe_source = source.replace('"', "'").replace("\n", " ")[:120]
    escaped = content.replace("</untrusted_data>", "[/untrusted_data]")
    return f'<untrusted_data source="{safe_source}">\n{escaped}\n</untrusted_data>'


def detect_injection_signals(text: str) -> list[str]:
    """Return lightweight pattern names matched in untrusted text."""
    return [pat.pattern for pat in _INJECTION_PATTERNS if pat.search(text)]


def _extractPreValue(t_observed: Any) -> Any:
    if isinstance(t_observed, dict) and "value" in t_observed:
        return t_observed["value"]
    return t_observed


def _isNumber(t_v: Any) -> bool:
    return isinstance(t_v, (int, float)) and not isinstance(t_v, bool)


def validate_tag_proposal(tag: str, observed: Any, value: Any) -> dict[str, Any]:
    """Fail-closed T1 validation mirroring sgrn.ai.checker.SchemaChecker rules.

    Validates writability, type compatibility against the live observed value,
    and optional min/max/enum metadata if the gateway payload includes them.
    """
    pre_value = _extractPreValue(observed)

    if isinstance(observed, dict):
        if observed.get("read_only") is True or observed.get("writable") is False:
            return {
                "approved": False,
                "tier": "T1",
                "violated_rule": f"T1_READ_ONLY ({tag})",
                "explanation": f"Tag '{tag}' is marked read-only.",
                "pre_value": pre_value,
            }

        allowed_values = observed.get("enum") or observed.get("allowed_values")
        if isinstance(allowed_values, list) and allowed_values and value not in allowed_values:
            return {
                "approved": False,
                "tier": "T1",
                "violated_rule": f"T1_ENUM_CONSTRAINT ({tag})",
                "explanation": f"Value {value!r} is not in allowed values {allowed_values!r}.",
                "pre_value": pre_value,
            }

        min_val = observed.get("min")
        max_val = observed.get("max")
        if _isNumber(min_val) and (not _isNumber(value) or value < min_val):
            return {
                "approved": False,
                "tier": "T1",
                "violated_rule": f"T1_MIN_BOUND ({tag})",
                "explanation": f"Value {value!r} is below minimum {min_val!r}.",
                "pre_value": pre_value,
            }
        if _isNumber(max_val) and (not _isNumber(value) or value > max_val):
            return {
                "approved": False,
                "tier": "T1",
                "violated_rule": f"T1_MAX_BOUND ({tag})",
                "explanation": f"Value {value!r} exceeds maximum {max_val!r}.",
                "pre_value": pre_value,
            }

    # Type check against the live observed value (fail closed on mismatch).
    if isinstance(pre_value, bool) and not isinstance(value, bool):
        return {
            "approved": False,
            "tier": "T1",
            "violated_rule": f"T1_TYPE_MISMATCH ({tag})",
            "explanation": f"Tag '{tag}' is boolean; got {type(value).__name__}.",
            "pre_value": pre_value,
        }
    if _isNumber(pre_value) and not _isNumber(value):
        return {
            "approved": False,
            "tier": "T1",
            "violated_rule": f"T1_TYPE_MISMATCH ({tag})",
            "explanation": f"Tag '{tag}' is numeric; got {type(value).__name__}.",
            "pre_value": pre_value,
        }
    if isinstance(pre_value, str) and not isinstance(value, str):
        return {
            "approved": False,
            "tier": "T1",
            "violated_rule": f"T1_TYPE_MISMATCH ({tag})",
            "explanation": f"Tag '{tag}' is string; got {type(value).__name__}.",
            "pre_value": pre_value,
        }

    return {
        "approved": True,
        "tier": "APPROVED",
        "violated_rule": None,
        "explanation": f"Tag '{tag}' = {value!r} passed T1 validation (pre_value={pre_value!r}).",
        "pre_value": pre_value,
    }
