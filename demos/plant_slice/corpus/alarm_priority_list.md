# Alarm priority list

Alarm records expose `active`, `acknowledged`, `code` and `priority`.
Priority 0 is informational, 1 is warning, 2 is alarm, and 3 is critical.
The active alarm count and `any_critical` flag are read-only indicators for
the operator's review.
