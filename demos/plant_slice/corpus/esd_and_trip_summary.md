# ESD and trip summary

SafetySystems exposes `esd_signal`, `esd_reason_code`, active alarms and the
trip limits. The simulator uses reason code 4001 for its automatic ESD,
90 bar for high pressure, 320 C for high temperature, and 0.9 bar for high
bed differential pressure. An ESD is observed state, not permission to write.
