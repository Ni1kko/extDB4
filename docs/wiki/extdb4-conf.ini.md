# `extdb4-conf.ini` Reference

extDB4 loads `extdb4-conf.ini` (case-insensitive search for `extdb4-conf.ini`, `extDB4-conf.ini`, or a previously randomized `extdb4-conf-*.ini`) from the same directory as `extDB4_x64.dll` / `extDB4_x64.so` (i.e. `@extDB4/intercept/`).

Both `Version = 1` (legacy) and `Version = 2` configs are accepted.

---

## Example Configuration

```ini
[Main]
Version = 2
Randomize Config File = false
Allow Reset = false
Threads = 0

[Log]
Flush = true
Level = info

[ExtDB_Profile1]
IP = 127.0.0.1
Port = 3306
Username = arma_srv
Password = strong_random_password
Database = arma_server
Charset = utf8mb4
Min Connections = 1
Max Connections = 12
Connect Timeout = 10
Read Timeout = 30
Write Timeout = 30
Idle Timeout = 600
SSL = false
SSL Verify = false

[ExtDB_Profile2]
IP = db-internal.example.net
Port = 3306
Username = analytics_srv
Password = another_password
Database = arma_analytics
SSL = true
SSL Verify = true
SSL CA = /etc/ssl/certs/ca-certificates.crt
```

---

## `[Main]` Section

| Key | Default | Description |
|---|---|---|
| `Version` | `1` | Config version (`1` or `2`). |
| `Randomize Config File` | `false` | When `true`, renames `extdb4-conf.ini` to `extdb4-conf-<8CHARS>.ini` on first load to harden against file-patching leaks. |
| `Allow Reset` | `false` | Enables the `resetDatabaseLock` SQF command (useful during development/mission rotation; keep `false` in production). |
| `Threads` *(alias: `Thread`)* | `0` | Worker thread count for async queries (`0` = auto-detect: min `2`, max `6`; manual cap `32`). |

---

## `[Log]` Section

| Key | Default | Description |
|---|---|---|
| `Flush` | `true` | Flush log file to disk after every `INFO`/`DEBUG` line (`WARN`/`ERROR` always flush immediately). |
| `Level` | `info` | Minimum log level: `debug`, `info`, `warn`, or `error`. |

---

## `[<ProfileName>]` Database Profile Sections

You may define as many named database profiles as needed (e.g. `[ExtDB_Profile1]`, `[EconomyDB]`, `[LogsDB]`) and connect any or all of them via `setDatabaseProfile`.

| Key | Default | Description |
|---|---|---|
| `IP` *(alias: `Host`)* | `127.0.0.1` | MariaDB / MySQL server hostname or IP. |
| `Port` | `3306` | TCP port. |
| `Username` *(alias: `User`)* | *(required)* | Database username. |
| `Password` | *(empty)* | Database password. |
| `Database` | *(required)* | Target database/schema name. |
| `Charset` | `utf8mb4` | Connection character set (recommended: `utf8mb4`). |
| `Socket` | *(empty)* | Optional Linux Unix domain socket path (e.g. `/run/mysqld/mysqld.sock`). |
| `Min Connections` | `1` | Minimum warm idle connections kept alive by the periodic idle cleaner. |
| `Max Connections` | `16` | Maximum concurrent connections in this profile's pool (requests wait up to 15s if saturated). |
| `Connect Timeout` | `10` | TCP/handshake timeout in seconds. |
| `Read Timeout` | `30` | Socket read timeout in seconds. |
| `Write Timeout` | `30` | Socket write timeout in seconds. |
| `Idle Timeout` | `600` | Seconds before excess idle connections above `Min Connections` are closed. |
| `SSL` | `false` | Enforce TLS/SSL encryption (Windows native Schannel / Linux OpenSSL). |
| `SSL Verify` | `false` | Verify server TLS certificate against CA. |
| `SSL CA` | *(empty)* | Path to CA certificate bundle PEM. |
| `SSL Cert` | *(empty)* | Optional client certificate PEM (mTLS). |
| `SSL Key` | *(empty)* | Optional client private key PEM (mTLS). |
