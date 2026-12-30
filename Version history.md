# OpenRTTY version history

Rules (the same as OpenLogBook's): a new feature adds 1 to the middle number and resets the last; a fix or small change adds 1 to the last number.

| Version | Date | Kind | Change |
|---|---|---|---|
| 1.0.0 | 2026-12-30 | Start | First program: receives and sends RTTY by sound or FSK, radio control, messages, contests, contacts into OpenLogBook |

Files in `src/shared` come from OpenLogBook 2.1.10. Changed there: other names for the program, its test variables and its window classes; the RTS and DTR lines of a serial port can be set (`Port::line`); equal columns with gaps between them (`Grid`).
