# Data Types & Date/Time Handling

Because extDB4 exchanges native `game_value` objects directly with Arma 3 via Intercept, every MariaDB/MySQL type is converted accurately without string serialization hacks.

---

## MariaDB → SQF Type Mapping

| MariaDB / MySQL Type | Native SQF Type | Notes |
|---|---|---|
| `NULL` | `objNull` | Or `""` if `Null As Empty = true` |
| `TINYINT`, `SMALLINT`, `MEDIUMINT`, `INT`, `YEAR` | `Number` (`Scalar`) | Use column output transform `col-bool` for `TINYINT(1)` flags |
| `BIGINT` / `BIGINT UNSIGNED` | `Number` or `String` | **Auto-protected:** `|val| <= 16,777,216` → `Number`; `|val| > 16,777,216` → `String` |
| `FLOAT`, `DOUBLE`, `DECIMAL`, `NEWDECIMAL` | `Number` (`Scalar`) | Exact double read from MariaDB, narrowed to SQF float |
| `BIT(1)` | `Bool` | Multi-bit `BIT(n)` returned as `Number` |
| `CHAR`, `VARCHAR`, `ENUM`, `SET` | `String` | Full UTF-8 (`utf8mb4`) |
| `TINYTEXT`, `TEXT`, `MEDIUMTEXT`, `LONGTEXT`, `JSON`, `BLOB` | `String` | Dynamically fetched via `mysql_stmt_fetch_column` — **no size limit** |
| `DATE` | `Array` | `[Year, Month, Day]` (e.g. `[2026, 12, 17]`) |
| `TIME` | `Array` | `[Hour, Minute, Second]` (e.g. `[14, 30, 0]`) |
| `DATETIME`, `TIMESTAMP` | `Array` | `[Year, Month, Day, Hour, Minute, Second]` (e.g. `[2026, 12, 17, 14, 30, 0]`) |

---

## 64-Bit Integer & SteamID64 Precision Protection

Arma 3 SQF numbers are **32-bit IEEE-754 floats**, which can only represent integers accurately up to **$2^{24} = 16,777,216$**. Passing a 64-bit SteamID like `76561199242507277` as an SQF `Scalar` silently corrupts it to `7.65612e+016`.

extDB4 automatically protects against this:
- Any `BIGINT` column (or `insertIdNum`) with `|value| > 16,777,216` is automatically returned as an exact SQF **`String`**.
- `_meta get "insertId"` is **always** returned as a `String`.
- Best practice: Store SteamID64s in `VARCHAR(32)` columns so both MariaDB and SQF always treat them as exact strings.

---

## SQF → MariaDB Parameter Binding

| SQF Input Type | MariaDB Bound Type | Notes |
|---|---|---|
| `String` | `MYSQL_TYPE_STRING` | Bound verbatim with exact byte length (no escaping needed) |
| `Number` (`Scalar`) | `MYSQL_TYPE_LONGLONG` or `MYSQL_TYPE_DOUBLE` | Whole numbers within exact float range bind as 64-bit int; decimals bind as `double` |
| `Bool` | `MYSQL_TYPE_TINY` | `1` (`true`) or `0` (`false`) |
| `objNull` / `nil` | `MYSQL_TYPE_NULL` | Real SQL `NULL` |
| `Array` | `MYSQL_TYPE_STRING` | Serialized as a safe SQF literal string (or JSON when `param-json` transform is set) |
| `HashMap` | Named param bindings or `MYSQL_TYPE_STRING` | Top-level `HashMap` binds `:named` placeholders; nested `HashMap` serializes as SQF/JSON |

---

## Safe SQF Literal Parsing (`col-sqf`)

In extDB3, storing Arma loadouts (`getUnitLoadout`), inventories, or positions meant running `call compile` on database strings—opening a classic **server-side RCE exploit** if a player injected SQF code into a DB field.

With extDB4's `col-sqf` output transform (e.g. `Output = aliases-sqf, gear-sqf, position-sqf`), extDB4 parses the column in C++ using a strict **data-only recursive-descent parser** (`SqfLiteralParser`):
- Accepts only arrays `[...]`, strings `"..."` / `'...'`, numbers, `true`/`false`, and `objNull`/`nil` (depth capped at 32).
- **Rejects any executable code** (`spawn`, `call`, `{...}`, commands) and never evaluates code—so your mission receives a real native SQF `Array` safely!
