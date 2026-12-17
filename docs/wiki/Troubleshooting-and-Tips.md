# Troubleshooting & Best Practices

---

## Security Best Practices

1. **Always lock extDB4 after setup:** Generate a random lock key (`getDatabaseRandomString 16`), lock with `_lockKey setDatabaseLock true`, and store keys in `uiNamespace` using `compileFinal` (done automatically by `ExtDB4_fnc_setupConnection`). Never broadcast protocol or lock keys via `publicVariable`.
2. **Always use prepared statements:** Use `SQL_CUSTOM` templates or parameterized `[sql, params]` arrays/HashMaps. Never build SQL strings with `format ["... '%1' ...", name _player]`.
3. **Never run `call compile` on DB output:** Use the native API (`dbQuery` / `dbQueryMap` / `dbAsync`) and `col-sqf` transforms in `sql_custom.ini`.
4. **Use a dedicated least-privilege MariaDB account:** Grant only `SELECT, INSERT, UPDATE, DELETE` on your mission database (`'arma_srv'@'127.0.0.1'`), never `root` or `SUPER`.
5. **Keep `Allow Reset = false` in production:** Only enable `Allow Reset = true` on local dev / Eden test machines.

---

## Where to Check Logs

1. **extDB4 native log:**
   `@extDB4/intercept/logs/<Year>/<Month>/<Day>/extDB4_HH-MM-SS.log`
   Set `Level = debug` and `Flush = true` under `[Log]` in `extdb4-conf.ini` when diagnosing queries or template parsing.
2. **Arma 3 Server RPT:**
   Verify Intercept loaded `extDB4_x64.dll` / `extDB4_x64.so` (`Intercept Loading Plugin: extDB4` → `"Intercept: Load completed [extDB4]"`).

---

## Common Issues & Fixes

### `getDatabaseVersion` is `nil` / Plugin not loaded
- Confirm you are running **64-bit** Arma 3 (`arma3server_x64.exe` / `arma3server_x64`).
- Verify `intercept_x64.dll` (or `.so`) is in the mod root (`@extDB4/`), `intercept_core.pbo` + `extDB4.pbo` are in `@extDB4/addons/`, and `extDB4_x64.dll` (or `.so`) is in `@extDB4/intercept/`.
- Check the RPT for `CallExtension loaded: intercept` and `Intercept Loading Plugin: extDB4`.

### `Config file extdb4-conf.ini not found`
- `extdb4-conf.ini` must be placed in the **same directory as `extDB4_x64.dll` / `extDB4_x64.so`** (`@extDB4/intercept/extdb4-conf.ini`), **not** in the Arma 3 root folder!
- Notice extDB4 will **not** crash or kill Arma 3 if the file is missing—it logs a warning and retries lazily when `setDatabaseProfile` is called.

### `Access denied for user` or Connection Refused
- Double-check `IP`, `Port` (e.g. `3306` or XAMPP's `3308`), `Username`, `Password`, and `Database` in `extdb4-conf.ini`.
- Ensure your MariaDB user host matches (`'user'@'127.0.0.1'` vs `'user'@'localhost'`). On Linux, if using `localhost`, MariaDB may prefer Unix sockets—either set `IP = 127.0.0.1` for TCP or set `Socket = /run/mysqld/mysqld.sock`.
- Verify live connectivity from SQF with `dbPing "ExtDB_Profile1"` and inspect metrics with `dbStats "ExtDB_Profile1"`.

### `SQL_CUSTOM` fails to load
- Open `@extDB4/intercept/logs/.../extDB4_*.log` — every syntax error, missing SQL line, or unknown transform option is logged with the exact section name and line number!
- Confirm the `.ini` file is inside `@extDB4/intercept/sql_custom/`.

### Testing in Eden 3DEN Editor
- `extDB4.pbo`'s `fn_preInit.sqf` automatically skips initialization in the Main Menu and inside the 3DEN Editor, and initializes cleanly when you launch **Multiplayer Preview** (`Play in Multiplayer`).
- Use `examples/mpmissions/template.Stratis` + `addon/sql/extdb4_test_schema.sql` as a ready-to-run verification harness.
