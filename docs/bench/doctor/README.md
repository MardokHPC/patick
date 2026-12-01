# Doctor artifacts

| file | command | date | machine |
|---|---|---|---|
| `1.json` | `patick doctor --json` | 2026-12-01 | Intel i7-8700K, Windows 10 19045, MSVC 19.51, TSC 3.696 GHz |

The document carries `"date":null` on purpose: the doctor has no portable calendar, and the date
belongs to whoever captures the file, which is here. The JSON is the exact stdout of the command,
never edited.

`1.json` is a machine that is trusted, with `drift` `not_evaluated` because QPC may be the TSC on
Windows 10+, and `governor` `not_applicable` because Windows reports a power plan and not a
governor.

Captured with the machine otherwise idle. The same command run immediately after a full build
answered `NOISY_NEIGHBOR` with exit code 2 (`noisy` `fail`, the compiler and the antivirus scan still
holding the CPU) and a second run on the idle machine was trusted again: the check fires on a busy
machine, which is why the capture is taken alone. That refused document was not kept, so it is not
an artifact and no number from it is quoted.
