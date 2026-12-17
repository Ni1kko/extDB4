#include "core/db_value.hpp"
#include "core/ini_parser.hpp"
#include "core/md5.hpp"
#include "core/string_utils.hpp"
#include "core/version.hpp"
#include "protocols/protocol_manager.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

using namespace extdb4;

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool cond, const std::string& label, const std::string& detail = {}) {
    if (cond) {
        ++g_passed;
        std::cout << "[PASS] " << label << "\n";
    } else {
        ++g_failed;
        std::cerr << "[FAIL] " << label;
        if (!detail.empty()) std::cerr << " -> " << detail;
        std::cerr << "\n";
    }
}

void run_unit_tests() {
    std::cout << "=== Offline Unit Tests ===\n";

    // MD5 & BattlEye GUID
    check(md5_hex("") == "d41d8cd98f00b204e9800998ecf8427e", "MD5 empty vector");
    check(md5_hex("hello") == "5d41402abc4b2a76b9719d911017c592", "MD5 hello vector");
    const std::string guid = steamid64_to_beguid("76561199242507277");
    check(guid.size() == 32, "BEGUID 32-char MD5 length", guid);
    check(steamid64_to_beguid("not_a_steamid").empty(), "BEGUID rejects invalid SteamID");

    // Ordinal & string utilities
    check(number_to_ordinal(1) == "1st" && number_to_ordinal(2) == "2nd" &&
          number_to_ordinal(3) == "3rd" && number_to_ordinal(11) == "11th" &&
          number_to_ordinal(21) == "21st", "number_to_ordinal");

    // INI parser with dots, colons, comments, and continuations
    IniFile ini;
    std::string err;
    const char* sample_ini = R"(
; Comment line
[Default]
Version = 2
Strip Chars = `/\
Return Mode = Map

[my.dotted.section]
SQL = SELECT steamid, name
    FROM players WHERE steamid = :steamid
Output = aliases-sqf, admin-bool
)";
    check(ini.parse(sample_ini, err), "INI parse with dots and continuations", err);
    const auto* sec = ini.find_section("my.dotted.section");
    check(sec != nullptr, "INI section with dots preserved");
    if (sec) {
        check(sec->get_string("SQL") == "SELECT steamid, name FROM players WHERE steamid = :steamid",
              "INI multi-line continuation joined", sec->get_string("SQL"));
    }

    // Safe SQF literal parser (must parse valid data arrays and reject injected SQF code)
    auto parsed_gear = SqfLiteralParser::parse(R"(["U_B_CombatUniform",["FirstAidKit","30Rnd_65x39"],true,1250,objNull])");
    check(parsed_gear.has_value() && parsed_gear->type == DbValue::Type::Array &&
          parsed_gear->array_val.size() == 5, "Safe SQF literal parses nested array");
    if (parsed_gear && parsed_gear->array_val.size() == 5) {
        check(parsed_gear->array_val[0].str_val == "U_B_CombatUniform", "SQF string element");
        check(parsed_gear->array_val[1].array_val.size() == 2, "SQF nested array element");
        check(parsed_gear->array_val[2].type == DbValue::Type::Bool && parsed_gear->array_val[2].bool_val, "SQF bool element");
        check(parsed_gear->array_val[3].int_val == 1250, "SQF integer element");
        check(parsed_gear->array_val[4].is_null(), "SQF objNull element");
    }

    auto malicious = SqfLiteralParser::parse(R"([] spawn { serverNamespace setVariable ["WDP_AC_ExemptSet", createHashMap]; })");
    check(!malicious.has_value(), "Safe SQF parser rejects executable code injection");
}

void run_live_mariadb_tests(const std::string& host, unsigned int port,
                            const std::string& user, const std::string& pass,
                            const std::string& db) {
    std::cout << "\n=== Live MariaDB Integration Tests (" << host << ":" << port << "/" << db << ") ===\n";

    const std::filesystem::path tmp_dir = std::filesystem::temp_directory_path() / "extdb4_live_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir / "sql_custom", ec);

    // Write test extdb4-conf.ini
    {
        std::ofstream f(tmp_dir / "extdb4-conf.ini");
        f << "[Main]\n"
          << "Version = 2\n"
          << "Allow Reset = true\n"
          << "Threads = 4\n\n"
          << "[Log]\n"
          << "Flush = true\n"
          << "Level = debug\n\n"
          << "[TestProfile]\n"
          << "IP = " << host << "\n"
          << "Port = " << port << "\n"
          << "Username = " << user << "\n"
          << "Password = " << pass << "\n"
          << "Database = " << db << "\n"
          << "Max Connections = 8\n";
    }

    // Write modern + legacy SQL_CUSTOM template file
    {
        std::ofstream f(tmp_dir / "sql_custom" / "test_custom.ini");
        f << "[Default]\n"
          << "Version = 2\n"
          << "Return Mode = Map\n"
          << "Retries = 2\n\n"
          << "[upsertPlayer]\n"
          << "SQL = INSERT INTO extdb4_test_players (steamid, name, aliases, cash, bank, gear, admin, notes) "
             "VALUES (:steamid, :name, :aliases, :cash, :bank, :gear, :admin, :notes) "
             "ON DUPLICATE KEY UPDATE name = VALUES(name), aliases = VALUES(aliases), cash = VALUES(cash), "
             "bank = VALUES(bank), gear = VALUES(gear), admin = VALUES(admin), notes = VALUES(notes)\n"
          << "Return InsertID = true\n\n"
          << "[getPlayer]\n"
          << "SQL = SELECT steamid, name, aliases, cash, bank, gear, admin, notes, updated_at "
             "FROM extdb4_test_players WHERE steamid = :steamid\n"
          << "Output = aliases-sqf, gear-sqf, admin-bool\n\n"
          << "[legacyGetPlayer]\n"
          << "SQL1_1 = SELECT name, cash, bank FROM extdb4_test_players\n"
          << "SQL1_2 = WHERE steamid = ?\n"
          << "SQL1_INPUTS = 1\n"
          << "Return Mode = Array\n\n"
          << "[transferFunds]\n"
          << "Transaction = true\n"
          << "SQL1 = UPDATE extdb4_test_players SET bank = bank - :amount WHERE steamid = :from AND bank >= :amount\n"
          << "SQL2 = UPDATE extdb4_test_players SET bank = bank + :amount WHERE steamid = :to\n";
    }

    ExtEngine engine;
    check(engine.initialize(tmp_dir), "Engine initialize", engine.last_init_error());
    check(engine.is_config_loaded(), "Config loaded");

    std::string err;
    check(engine.connect_profile("TestProfile", "TestProfile", err), "Connect MariaDB profile", err);
    check(engine.ping_profile("TestProfile", err), "Ping MariaDB profile", err);
    check(engine.add_protocol("TestProfile", "SQL", "sql_proto", "TEXT2", err), "Add SQL protocol", err);
    check(engine.add_protocol("TestProfile", "SQL_CUSTOM", "custom_proto", "test_custom.ini", err), "Add SQL_CUSTOM protocol", err);
    check(engine.add_protocol("", "LOG", "audit_log", "audit.log", err), "Add LOG protocol", err);

    // Setup fresh scratch table
    DbResult drop_r = engine.query_sync("sql_proto", "DROP TABLE IF EXISTS extdb4_test_players", DbValue::make_null());
    check(drop_r.ok, "DROP test table", drop_r.error);

    DbResult create_r = engine.query_sync("sql_proto",
        "CREATE TABLE extdb4_test_players ("
        "id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
        "steamid VARCHAR(32) NOT NULL UNIQUE,"
        "name VARCHAR(128) NOT NULL,"
        "aliases TEXT NOT NULL,"
        "cash INT NOT NULL DEFAULT 0,"
        "bank BIGINT NOT NULL DEFAULT 0,"
        "gear LONGTEXT NOT NULL,"
        "admin TINYINT(1) NOT NULL DEFAULT 0,"
        "notes VARCHAR(255) NULL,"
        "updated_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
        DbValue::make_null());
    check(create_r.ok, "CREATE test table with LONGTEXT + BIGINT + DATETIME", create_r.error);

    // Test SQL injection resistance + 80KB LONGTEXT + colon in player name + NULL + SQF array round-trip
    std::string huge_gear = "[\"Uniform_Big\",[";
    for (int i = 0; i < 4000; ++i) {
        if (i > 0) huge_gear += ",";
        huge_gear += "\"Item_Test_Gear_Entry\"";
    }
    huge_gear += "]]";
    check(huge_gear.size() > 80000, "Generated >80KB LONGTEXT loadout payload");

    const std::string sqli_name = "Nikko: '; DROP TABLE extdb4_test_players; -- \"quoted\"";
    DbValue upsert_params = DbValue::make_map({
        {"steamid", DbValue::make_string("76561199242507277")},
        {"name", DbValue::make_string(sqli_name)},
        {"aliases", DbValue::make_array({DbValue::make_string("Ni1kko"), DbValue::make_string("Uncle:Scrooge")})},
        {"cash", DbValue::make_int(5000)},
        {"bank", DbValue::make_int(250000)},
        {"gear", DbValue::make_string(huge_gear)},
        {"admin", DbValue::make_bool(true)},
        {"notes", DbValue::make_null()}
    });
    DbResult up_r = engine.query_sync("custom_proto", "upsertPlayer", upsert_params);
    check(up_r.ok && up_r.insert_id > 0, "SQL_CUSTOM named-param upsert with >80KB LONGTEXT + SQLi name", up_r.error);

    // Insert second player for transaction test
    DbValue p2 = DbValue::make_map({
        {"steamid", DbValue::make_string("76561198000000002")},
        {"name", DbValue::make_string("Player Two")},
        {"aliases", DbValue::make_array({DbValue::make_string("P2")})},
        {"cash", DbValue::make_int(1000)},
        {"bank", DbValue::make_int(50000)},
        {"gear", DbValue::make_array()},
        {"admin", DbValue::make_bool(false)},
        {"notes", DbValue::make_string("Clean note")}
    });
    check(engine.query_sync("custom_proto", "upsertPlayer", p2).ok, "Insert second player");

    // Fetch player via SQL_CUSTOM named param -> verify >80KB LONGTEXT, SQF parsed array, bool, NULL, SQLi string intact
    DbResult get_r = engine.query_sync("custom_proto", "getPlayer",
        DbValue::make_map({{"steamid", DbValue::make_string("76561199242507277")}}));
    check(get_r.ok && get_r.rows.size() == 1 && get_r.return_as_map, "SQL_CUSTOM getPlayer returned 1 row in Map mode", get_r.error);
    if (get_r.ok && get_r.rows.size() == 1) {
        const auto& row = get_r.rows[0];
        check(row[0].str_val == "76561199242507277", "SteamID64 intact");
        check(row[1].str_val == sqli_name, "SQLi/colon/quote player name stored & returned verbatim");
        check(row[2].type == DbValue::Type::Array && row[2].array_val.size() == 2 &&
              row[2].array_val[1].str_val == "Uncle:Scrooge", "aliases-sqf safely parsed into native DbValue::Array");
        check(row[4].int_val == 250000, "BIGINT bank exact");
        check(row[5].type == DbValue::Type::Array && row[5].array_val.size() == 2 &&
              row[5].array_val[1].array_val.size() == 4000, ">80KB LONGTEXT gear fetched completely and parsed into 4000-item array");
        check(row[6].type == DbValue::Type::Bool && row[6].bool_val == true, "admin-bool converted to native bool");
        check(row[7].is_null(), "SQL NULL preserved as DbValue::Null");
        check(row[8].type == DbValue::Type::DateTime && row[8].dt_val.year >= 2024, "DATETIME returned as structured DbDateTime");
    }

    // Legacy extDB3 colon-separated string call on SQL_CUSTOM
    const std::string legacy_str = engine.legacy_query_sync("custom_proto", "legacyGetPlayer:76561198000000002", true);
    check(legacy_str.find("[1,[[\"Player Two\",1000,50000]]]") == 0, "Legacy SQL_CUSTOM colon call", legacy_str);

    // SQL_CUSTOM atomic transaction test
    DbResult tx_r = engine.query_sync("custom_proto", "transferFunds", DbValue::make_map({
        {"from", DbValue::make_string("76561199242507277")},
        {"to", DbValue::make_string("76561198000000002")},
        {"amount", DbValue::make_int(25000)}
    }));
    check(tx_r.ok, "SQL_CUSTOM multi-statement Transaction", tx_r.error);

    DbResult check_bal = engine.query_sync("sql_proto",
        "SELECT bank FROM extdb4_test_players WHERE steamid = ?",
        DbValue::make_array({DbValue::make_string("76561198000000002")}));
    check(check_bal.ok && check_bal.rows.size() == 1 && check_bal.rows[0][0].int_val == 75000,
          "Direct parameterized SQL verifies transaction updated balance to 75000");

    // Atomic transaction rollback test (invalid second statement must roll back first statement)
    DbResult rb_r = engine.transaction_sync("sql_proto", {
        {"UPDATE extdb4_test_players SET bank = 999999 WHERE steamid = ?", {DbValue::make_string("76561198000000002")}, true},
        {"INSERT INTO nonexistent_table_force_rollback VALUES (1)", {}, false}
    });
    check(!rb_r.ok, "Failed transaction returns error");
    DbResult check_rb = engine.query_sync("sql_proto",
        "SELECT bank FROM extdb4_test_players WHERE steamid = ?",
        DbValue::make_array({DbValue::make_string("76561198000000002")}));
    check(check_rb.ok && check_rb.rows[0][0].int_val == 75000, "Failed transaction rolled back cleanly (still 75000)");

    // Async callback test
    std::atomic<bool> cb_done{false};
    bool cb_ok = false;
    check(engine.query_async_callback("custom_proto", "getPlayer",
        DbValue::make_map({{"steamid", DbValue::make_string("76561199242507277")}}), true,
        [&](DbResult r) {
            cb_ok = r.ok && r.rows.size() == 1;
            cb_done.store(true);
        }), "Async callback queued");
    for (int i = 0; i < 200 && !cb_done.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(cb_done.load() && cb_ok, "Async callback completed off main thread");

    // Native async ticket test (no 10KB chunking)
    const std::string tid = engine.query_async_ticket("custom_proto", "getPlayer",
        DbValue::make_map({{"steamid", DbValue::make_string("76561199242507277")}}), false);
    check(!tid.empty(), "Native async ticket created");
    for (int i = 0; i < 200 && !engine.is_ticket_ready(tid); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    DbResult fetched;
    check(engine.fetch_ticket(tid, fetched) && fetched.ok && fetched.rows.size() == 1,
          "Native async ticket fetched >80KB result in single shot");

    // Legacy multipart fetch (>9999 bytes) bug-fix verification
    const std::string legacy_tid_resp = engine.legacy_query_async("sql_proto",
        "SELECT gear FROM extdb4_test_players WHERE steamid='76561199242507277'");
    check(legacy_tid_resp.rfind("[2,\"", 0) == 0, "Legacy async ticket response format", legacy_tid_resp);
    const std::string ltid = legacy_tid_resp.substr(4, legacy_tid_resp.size() - 6);
    std::string sp;
    for (int i = 0; i < 200; ++i) {
        sp = engine.legacy_fetch_single_part(ltid);
        if (sp != "[3]") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(sp == "[5]", "Legacy single-part correctly signals [5] multipart for >80KB payload", sp);
    std::string reassembled;
    while (true) {
        std::string chunk = engine.legacy_fetch_multi_part(ltid);
        if (chunk.empty()) break;
        reassembled += chunk;
    }
    check(reassembled.size() > 80000 && reassembled.rfind("[1,", 0) == 0 && reassembled.back() == ']',
          "Legacy multipart reassembled complete >80KB payload with zero dropped first/last chunks");

    // LOG protocol & Lock/Unlock test
    check(engine.query_sync("audit_log", "extDB4 v2.0.0 live integration test entry", DbValue::make_null()).ok,
          "LOG protocol writes safely");
    check(engine.set_lock("SecretLock123", true) && engine.is_locked(), "Database lock engaged");
    check(!engine.set_lock("WrongCode", false) && engine.is_locked(), "Wrong unlock code rejected");
    check(engine.set_lock("SecretLock123", false) && !engine.is_locked(), "Correct unlock code unlocks");

    // Cleanup scratch table
    check(engine.query_sync("sql_proto", "DROP TABLE IF EXISTS extdb4_test_players", DbValue::make_null()).ok,
          "Cleanup scratch table");

    const EngineStats st = engine.stats("TestProfile");
    check(st.has_pool && st.pool.queries_total >= 8 && st.pool.idle_connections >= 1,
          "EngineStats telemetry accurate");

    engine.shutdown();
    std::filesystem::remove_all(tmp_dir, ec);
}

} // namespace

int main(int argc, char** argv) {
    std::cout << "extDB4 v" << EXTDB4_VERSION << " Native Verification Suite\n\n";
    run_unit_tests();

    std::string host = "127.0.0.1";
    unsigned int port = 0;
    std::string user = "root";
    std::string pass;
    std::string db = "extdb4_test";

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--host" && i + 1 < argc) host = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = static_cast<unsigned int>(std::stoul(argv[++i]));
        else if (arg == "--user" && i + 1 < argc) user = argv[++i];
        else if (arg == "--pass" && i + 1 < argc) pass = argv[++i];
        else if (arg == "--db" && i + 1 < argc) db = argv[++i];
    }

    if (port > 0) {
        run_live_mariadb_tests(host, port, user, pass, db);
    } else {
        std::cout << "\n(Skipping live MariaDB tests — pass --port 3308 --db extdb4_test to run)\n";
    }

    std::cout << "\n========================================\n";
    std::cout << "Results: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
