/*

	Filename: 	setupConnection.sqf
	Project: 	extDB4
	Author:		Fallox Labs
	Web:		https://github.com/Ni1kko/extDB4

*/

params [
    ["_profileName", "", [""]],
    ["_profileProtocol", "SQL", [""]],
    ["_profileProtocolInit", "TEXT2", [""]],
    ["_protocolAlias", "", [""]]
];

private _isCustom = (toUpper _profileProtocol) in ["SQL_CUSTOM", "SQL_CUSTOM_V2"];
private _storeKey = if (_protocolAlias isEqualTo "") then { _profileName } else { _protocolAlias };

private _protocolNameVariable = ["extdb_var_database_protocolname", _storeKey] joinString "_";
private _lockVariable = "extdb_var_database_lock";
private _connectedVariable = ["extdb_var_database_connected", _storeKey] joinString "_";
private _preparedVariable = ["extdb_var_database_prepared", _storeKey] joinString "_";

private _isConnected = !isNil { uiNamespace getVariable _connectedVariable };
private _connectedProfiles = uiNamespace getVariable ["extdb_var_database_profiles", []];
private _connectedProfilesCount = (count _connectedProfiles) + 1;
private _databaseLockKey = ["lock"] call ExtDB4_fnc_getProtocolKey;

try {
    if (isRemoteExecuted) throw "Remote execution not allowed";
    if (_profileName isEqualTo "") throw "No database profile specified";
    if (!isServer) throw "extDB4 is server-only";
    if (isNil { getDatabaseVersion }) throw "extDB4 Intercept plugin is not loaded";

    if (_isConnected) then {
        [format ["Profile (%1) already connected under key (%2)", _profileName, _storeKey]] call ExtDB4_fnc_log;
    } else {
        private _keyLength = round (random [10, 14, 18]);
        private _protocolName = getDatabaseRandomString _keyLength;

        if (_databaseLockKey isEqualTo "") then {
            _databaseLockKey = getDatabaseRandomString _keyLength;
        };

        if (getDatabaseLock) then {
            _databaseLockKey setDatabaseLock false;
            if (getDatabaseLock) throw "Unable to unlock extDB4";
        };

        if !(setDatabaseProfile _profileName) throw format ["Failed to connect profile (%1)", _profileName];
        [format ["Profile (%1) connected (v%2)", _profileName, getDatabaseVersion]] call ExtDB4_fnc_log;

        if !(_profileName setDatabaseProfileProtocol [_profileProtocol, _protocolName, _profileProtocolInit]) throw format ["Failed to load protocol %1 (%2)", _profileProtocol, _profileProtocolInit];
        [format ["Protocol %1 loaded for (%2)", _profileProtocol, _storeKey]] call ExtDB4_fnc_log;

        if !(_databaseLockKey setDatabaseLock true) throw "Failed to lock extDB4";

        _isConnected = true;
        _connectedProfiles pushBackUnique _storeKey;
        uiNamespace setVariable ["extdb_var_database_profiles", _connectedProfiles];
        uiNamespace setVariable [_preparedVariable, compileFinal str _isCustom];
        uiNamespace setVariable [_protocolNameVariable, compileFinal str _protocolName];
        if (isNil { uiNamespace getVariable _lockVariable }) then {
            uiNamespace setVariable [_lockVariable, compileFinal str _databaseLockKey];
        };
        uiNamespace setVariable [_connectedVariable, compileFinal str _isConnected];
        [format ["Database #%1 ready (%2 -> %3)", _connectedProfilesCount, _profileName, _storeKey]] call ExtDB4_fnc_log;
    };
} catch {
    [format ["Setup error: %1", _exception]] call ExtDB4_fnc_log;
    _isConnected = false;
};

_isConnected
