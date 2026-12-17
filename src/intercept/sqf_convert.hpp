#pragma once

#include "core/db_value.hpp"
#include "protocols/protocol_manager.hpp"

#ifndef INTERCEPT_NO_SQF
#define INTERCEPT_NO_SQF
#endif
#include <intercept.hpp>
#include <client/sqf/core.hpp>

namespace extdb4 {

// Maximum integer exactly representable in Arma 3's 32-bit IEEE-754 float (2^24)
constexpr int64_t kSqfExactIntLimit = 16777216LL;

// Converts an Intercept SQF game_value into an engine-independent DbValue (must run on Arma main thread)
DbValue game_value_to_db(const intercept::types::game_value& gv, int depth = 0);

// Converts a DbValue into a native Arma SQF game_value (must run on Arma main thread)
intercept::types::game_value db_to_game_value(const DbValue& val, bool null_as_empty = false);

// Converts a full DbResult into native SQF [true, rows, metaHashMap] or [false, errorMessage]
intercept::types::game_value db_result_to_game_value(const DbResult& res);

// Converts EngineStats into a native SQF HashMap
intercept::types::game_value engine_stats_to_game_value(const EngineStats& s, std::size_t pending_callbacks);

} // namespace extdb4
