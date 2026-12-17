# Installation

extDB4 ships as a **self-contained, zero-CBA** Arma 3 server mod (`@extDB4`) with no external runtime DLL dependencies (`tbbmalloc_x64.dll`, `libmariadb.dll`, and Visual C++ Redistributable DLLs are **not** required).

---

## Requirements

- **Arma 3 x64** (Dedicated Server or Listen Server / Eden MP Preview, 64-bit)
- **MariaDB 10.4+** or **MySQL 8.0+** (with `utf8mb4` support)
- **OS:** Windows x64 or Linux x64 (Ubuntu / Debian / Rocky / Alma)

---

## Server Mod Layout

Copy `release/@extDB4` from the repository (or CI artifacts) into your Arma 3 server root:

```text
Arma 3/
└── @extDB4/
    ├── intercept_x64.dll              # (Windows) or intercept_x64.so (Linux)
    ├── addons/
    │   ├── intercept_core.pbo         # Zero-CBA Intercept bootstrap addon
    │   └── extDB4.pbo                 # extDB4 plugin declaration & SQF helpers
    └── intercept/
        ├── extDB4_x64.dll             # (Windows) or extDB4_x64.so (Linux)
        ├── extdb4-conf.ini            # Database connection profiles & pool config
        └── sql_custom/
            └── example.ini            # SQL_CUSTOM query templates
```

> **Note on Linux x64:** Place `extDB4_x64.so` inside `@extDB4/intercept/` and ensure the server user has execute permission (`chmod +x`) on both `intercept_x64.so` and `intercept/extDB4_x64.so`, and read/write permissions on `@extDB4/intercept/logs/`.

---

## Launching Arma 3

Load `@extDB4` as a **server-side mod** (clients never need to download it):

```text
-serverMod=@extDB4
```

### Running Alongside Other Intercept Mods (e.g. `@wdp_server_bridge`)

Intercept automatically discovers every `class Intercept` plugin across all loaded mods:

```text
-serverMod=@wdp_server_bridge;@extDB4
```

You can also drop `extDB4.pbo` into an existing Intercept mod's `addons/` folder and `extDB4_x64.dll` + `extdb4-conf.ini` + `sql_custom/` into its `intercept/` folder if you prefer a single unified server mod.

---

## Setting Up Your Database

1. Create a database and a least-privilege database user (avoid using `root` in production):

```sql
CREATE DATABASE IF NOT EXISTS `arma_server`
    CHARACTER SET utf8mb4
    COLLATE utf8mb4_unicode_ci;

CREATE USER 'arma_srv'@'127.0.0.1' IDENTIFIED BY 'strong_random_password';
GRANT SELECT, INSERT, UPDATE, DELETE, EXECUTE ON `arma_server`.* TO 'arma_srv'@'127.0.0.1';
FLUSH PRIVILEGES;
```

2. To try the included demo schema right away, import `addon/sql/extdb4_test_schema.sql`.
3. Edit `@extDB4/intercept/extdb4-conf.ini` with your host, port, username, password, and database name. See [[extdb4-conf.ini|extdb4-conf.ini]] for all options.
4. Start the server and check `@extDB4/intercept/logs/<Year>/<Month>/<Day>/extDB4_*.log` to confirm `MariaDBPool connected`.
