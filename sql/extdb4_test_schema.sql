-- extDB4 v2.0.0 Test Database Schema (MariaDB / MySQL, utf8mb4)
CREATE DATABASE IF NOT EXISTS `extdb4_test`
    CHARACTER SET utf8mb4
    COLLATE utf8mb4_unicode_ci;

USE `extdb4_test`;

CREATE TABLE IF NOT EXISTS `players` (
    `id`          BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `steamid`     VARCHAR(32)     NOT NULL,
    `name`        VARCHAR(128)    NOT NULL DEFAULT '',
    `aliases`     TEXT            NOT NULL,
    `cash`        INT             NOT NULL DEFAULT 0,
    `bank`        BIGINT          NOT NULL DEFAULT 25000,
    `gear`        LONGTEXT        NOT NULL,
    `admin`       TINYINT(1)      NOT NULL DEFAULT 0,
    `banned`      TINYINT(1)      NOT NULL DEFAULT 0,
    `alive`       TINYINT(1)      NOT NULL DEFAULT 1,
    `position`    VARCHAR(128)    NOT NULL DEFAULT '[]',
    `insert_time` DATETIME        NOT NULL DEFAULT CURRENT_TIMESTAMP,
    `last_seen`   DATETIME        NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    UNIQUE KEY `uq_players_steamid` (`steamid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS `vehicles` (
    `id`          BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `owner_pid`   VARCHAR(32)     NOT NULL,
    `classname`   VARCHAR(128)    NOT NULL,
    `side`        VARCHAR(16)     NOT NULL DEFAULT 'civ',
    `plate`       VARCHAR(32)     NOT NULL,
    `color`       INT             NOT NULL DEFAULT 0,
    `inventory`   LONGTEXT        NOT NULL,
    `fuel`        DOUBLE          NOT NULL DEFAULT 1.0,
    `damage`      DOUBLE          NOT NULL DEFAULT 0.0,
    `active`      TINYINT(1)      NOT NULL DEFAULT 0,
    `created_at`  DATETIME        NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    KEY `idx_vehicles_owner` (`owner_pid`),
    CONSTRAINT `fk_vehicles_owner` FOREIGN KEY (`owner_pid`)
        REFERENCES `players` (`steamid`) ON DELETE CASCADE
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

CREATE TABLE IF NOT EXISTS `audit_logs` (
    `id`          BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `steamid`     VARCHAR(32)     NULL,
    `event_type`  VARCHAR(64)     NOT NULL,
    `payload`     LONGTEXT        NOT NULL,
    `created_at`  DATETIME        NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`id`),
    KEY `idx_audit_steamid` (`steamid`),
    KEY `idx_audit_created` (`created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci;

INSERT INTO `players` (`steamid`, `name`, `aliases`, `cash`, `bank`, `gear`, `admin`, `banned`, `alive`, `position`)
VALUES (
    '76561199242507277',
    'Nikko',
    '["Ni1kko","Uncle Scrooge"]',
    5000,
    100000,
    '[]',
    1,
    0,
    1,
    '[0,0,0]'
)
ON DUPLICATE KEY UPDATE `last_seen` = CURRENT_TIMESTAMP;
