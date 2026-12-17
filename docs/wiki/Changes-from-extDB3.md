# Changes from extDB3

extDB4 v2.0 is a ground-up native C++17 rewrite that removes the structural bottlenecks of extDB3 while keeping familiar configuration concepts and backward-compatible commands.

---

## Side-by-Side Comparison

| Feature | extDB3 | extDB4 v2.0 |
|---|---|---|
| **Arma 3 Interface** | Legacy `callExtension` string buffer | Native **Intercept** SQF commands (`game_value` I/O) |
| **Max Result Size** | 10 KB per call (requires `[5]` multipart loops) | **Unlimited** — full result returned in one shot |
| **Result Deserialization** | `call compile` / `parseSimpleArray` (slow + RCE risk) | Direct native SQF `Array` & `HashMap` (zero `call compile`) |
| **Row Access Style** | Index-only (`_row select 14`) | Native **SQF `HashMap`** (`_row get "bank"`) or classic `Array` |
| **Async Delivery** | Busy-wait `waitUntil` polling `4:` / `5:` | **Main-thread SQF callbacks (`dbAsync`)** or single-shot `dbFetch` |
| **Parameter Passing** | Colon-separated string (`"call:a:b"`) — breaks on `:` | Native SQF `Array` or `HashMap` bound to `MYSQL_STMT` |
| **SQL_CUSTOM Syntax** | `SQL1_1`, `SQL1_INPUTS = 1,2,3` required | Clean `SQL = ...` with `:named` params + full extDB3 `.ini` compat |
| **`LONGTEXT` / `JSON`** | Throws `MYSQL_TYPE_LONG_BLOB not supported` | Dynamic `mysql_stmt_fetch_column` (any size, minimal RAM) |
| **64-bit SteamID / BIGINT** | Often mangled by 32-bit SQF float truncation | Auto-preserved as string when `|n| > 16,777,216` |
| **Transactions** | Manual raw SQL | Built-in `Transaction = true` & `dbTransaction` with auto-rollback |
| **External Allocator** | Required `tbbmalloc.dll` / `tbbmalloc_x64.dll` | **Removed** — native OS/C++17 allocator |
| **Build Dependencies** | Boost (100+ submodules) + TBB4 + old MariaDB | **Zero Boost, zero TBB** — only `intercept` + `mariadb-connector-c v3.4.12` |
| **Linux x64 Support** | Abandoned / broken on modern distros | First-class CI-verified `extDB4_x64.so` (GCC 15 / Ubuntu) |
| **Charset & Auth** | Legacy `utf8` + old auth plugins | Full `utf8mb4` + static `caching_sha2_password` / `ed25519` / TLS |

---

## Why `tbbmalloc` Was Removed

extDB3 overrode global `operator new` / `operator delete` to call Intel TBB4 (`tbbmalloc_x64.dll`) because older Windows 7 heap allocators suffered lock contention across worker threads.

On modern Windows 10/11/Server (Segment Heap / LFH) and Linux glibc, the native system allocator already uses lock-free per-thread caches, and Arma 3's own `game_value` objects use Real Virtuality's internal allocator anyway. Removing `tbbmalloc` eliminates an entire external DLL and removes a common source of server startup failures.
