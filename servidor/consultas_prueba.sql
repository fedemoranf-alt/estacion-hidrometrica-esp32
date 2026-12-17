-- Consultas para revisar la prueba nocturna en phpMyAdmin (pestaña SQL).
-- Cambiar 'lab-esp32' si en config_lab.h se usó otro NOMBRE_ESTACION.

-- 1. Resumen: cuántas llegaron, desde/hasta cuándo, memoria mínima
SELECT COUNT(*)          AS mediciones,
       MIN(fecha_local)  AS desde,
       MAX(fecha_local)  AS hasta,
       MIN(heap_libre)   AS heap_minimo,
       MAX(heap_libre)   AS heap_maximo,
       MAX(uptime_s)/3600 AS horas_encendido_max
FROM mediciones_wifi_prueba
WHERE estacion = 'lab-esp32';

-- 2. Por hora: con periodo de 60 s tienen que ser 60 por hora (menos = huecos)
SELECT DATE_FORMAT(fecha_local, '%Y-%m-%d %H:00') AS hora,
       COUNT(*)        AS mediciones,
       MIN(heap_libre) AS heap_min,
       MAX(heap_libre) AS heap_max
FROM mediciones_wifi_prueba
WHERE estacion = 'lab-esp32'
GROUP BY hora
ORDER BY hora;

-- 3. Reinicios: la primera medición después de cada arranque llega con uptime bajo
SELECT fecha_local, uptime_s, reinicio
FROM mediciones_wifi_prueba
WHERE estacion = 'lab-esp32' AND uptime_s < 150
ORDER BY id;

-- 4. Huecos: mediciones seguidas separadas por más de 90 s
SELECT a.fecha_local AS desde,
       MIN(b.ts_unix) - a.ts_unix AS segundos_sin_datos
FROM mediciones_wifi_prueba a
JOIN mediciones_wifi_prueba b
  ON b.estacion = a.estacion AND b.ts_unix > a.ts_unix
WHERE a.estacion = 'lab-esp32'
GROUP BY a.id, a.fecha_local, a.ts_unix
HAVING segundos_sin_datos > 90
ORDER BY a.ts_unix;
