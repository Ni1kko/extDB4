# Building from Source

extDB4 uses a single cross-platform CMake build (`CMakeLists.txt` + `extension/CMakeLists.txt`) with only two git submodules: `intercept` and `mariadb-connector-c`. Both **Windows x64** and **Linux x64** builds are verified continuously by GitHub Actions.

---

## 1. Clone with Submodules

```bash
git clone --recurse-submodules https://github.com/Ni1kko/extDB4.git
cd extDB4
```

If you already cloned without `--recurse-submodules`:

```bash
git submodule update --init --recursive
```

---

## 2. Build on Windows x64

### Prerequisites
- Visual Studio 2022 or 2026 (C++ Desktop Development workload)
- CMake 3.16+

### Build Commands

```powershell
cmake -S . -B build-win64 -A x64
cmake --build build-win64 --config Release --parallel
```

Outputs:
- `build-win64/bin/Release/extDB4_x64.dll` (statically linked CRT `/MT` + static `mariadbclient` + Windows Schannel TLS)
- `build-win64/bin/Release/extdb4_tests.exe`

### One-Command Build, Pack PBO & Deploy

```powershell
.\tools\BuildAndPack.ps1 -DeployToArma
```

This compiles Release x64, stages configs into `release/@extDB4/`, strips `//` line comments from SQF files before packing `extDB4.pbo`, and deploys directly to `D:\SteamLibrary\steamapps\common\Arma 3\@extDB4`.

---

## 3. Build on Linux x64

### Prerequisites (Ubuntu / Debian)

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake libssl-dev
```

### Build Commands

```bash
cmake -S . -B build-linux64 -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux64 --parallel
```

Outputs:
- `build-linux64/bin/extDB4_x64.so` (statically linked `libmariadbclient.a`, `libgcc`, `libstdc++`, dynamic `libc`/`libssl`/`libcrypto`)
- `build-linux64/bin/extdb4_tests`

---

## 4. Running the Verification Test Suite

### Offline Unit Tests (No DB Required)

```powershell
# Windows
.\build-win64\bin\Release\extdb4_tests.exe

# Linux
./build-linux64/bin/extdb4_tests
```

### Full Native + Live MariaDB Integration Suite (54 Tests)

```powershell
.\build-win64\bin\Release\extdb4_tests.exe `
    --host 127.0.0.1 --port 3308 `
    --user extdb4_dev --pass extdb4_local_dev `
    --db extdb4_test
```

The live suite verifies connection pooling, `SQL` & `SQL_CUSTOM` prepared statements, `:named` placeholders, >80 KB `LONGTEXT` dynamic fetching, SQL-injection payload integrity, `NULL`, `BIGINT`, `DATETIME`, atomic transaction commit & rollback, async callbacks, native tickets, legacy `[5]` multipart reassembly, `LOG`, and lock/unlock.

---

## CMake Options

| Option | Default | Description |
|---|---|---|
| `EXTDB4_BUILD_PLUGIN` | `ON` | Build the Arma 3 Intercept plugin (`extDB4_x64.dll` / `.so`) |
| `EXTDB4_BUILD_TESTS` | `ON` | Build the standalone `extdb4_tests` binary |
| `EXTDB4_USE_ENGINE_TYPES` | `OFF` | Enable `INTERCEPT_SQF_STRTYPE_RSTRING` directly |
