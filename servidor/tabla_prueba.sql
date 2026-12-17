-- Tabla de PRUEBA para el canal WiFi de la estación.
-- Ejecutar en phpMyAdmin (pestaña SQL) dentro de la base que corresponda.
-- La clave única (estacion, ts_unix) hace que un reenvío no duplique filas.

CREATE TABLE IF NOT EXISTS mediciones_wifi_prueba (
  id          INT UNSIGNED NOT NULL AUTO_INCREMENT,
  estacion    VARCHAR(64)  NOT NULL,
  ts_unix     INT UNSIGNED NOT NULL,          -- segundos UTC (igual que el DTU)
  fecha_local DATETIME     NOT NULL,          -- hora de Paraguay (UTC-3)
  lluvia_mm   DECIMAL(7,1) NOT NULL,          -- -1.0 = sensor sin lectura
  nivel_m     DECIMAL(7,3) NOT NULL,          -- -1.0 = sensor sin lectura
  uptime_s    INT UNSIGNED NULL,              -- segundos encendido al enviar (vuelve a ~0 = reinicio)
  heap_libre  INT UNSIGNED NULL,              -- memoria libre del ESP al enviar (bytes)
  reinicio    VARCHAR(16)  NULL,              -- motivo del último arranque (POWERON, PANIC...)
  recibido    TIMESTAMP    NOT NULL DEFAULT CURRENT_TIMESTAMP,
  PRIMARY KEY (id),
  UNIQUE KEY uk_estacion_ts (estacion, ts_unix)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
