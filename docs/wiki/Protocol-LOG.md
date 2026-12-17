# LOG Protocol

The `LOG` protocol provides fast, thread-safe custom log files written directly from C++ into `@extDB4/intercept/logs/<Year>/<Month>/<Day>/` without touching your database or cluttering the Arma 3 RPT.

---

## Registration

You can register `LOG` either via `addDatabaseProtocol` (uses `<protocolName>.log`) or `setDatabaseProfileProtocol` with an empty profile string to specify a custom filename:

```sqf
// Uses default filename under logs/<Year>/<Month>/<Day>/
private _auditLog = getDatabaseRandomString 10;
_auditLog addDatabaseProtocol "LOG";

// Or specify a clean filename (sanitized against path traversal)
"" setDatabaseProfileProtocol ["LOG", _auditLog, "economy_audit.log"];
```

---

## Writing Log Entries

Use `dbExecute` (async non-blocking) or `dbQuery` (sync):

```sqf
_auditLog dbExecute format [
    "TRANSFER | from=%1 | to=%2 | amount=%3",
    getPlayerUID _sender,
    getPlayerUID _receiver,
    _amount
];
```

Each entry is automatically timestamped in local time:

```text
[2026-12-17 14:32:10] TRANSFER | from=76561199242507277 | to=76561198000000002 | amount=25000
```

> **Path Safety:** Filenames are stripped of path separators and `..` sequences automatically, so log files can never escape the extDB4 logs directory.
