<?php
// Recibe mediciones de la estación por WiFi (HTTP POST) y las guarda en MySQL.
//
// Campos POST: estacion, ts (unix UTC), lluvia, nivel, token
// Respuestas:  "OK:<id>"  nueva fila
//              "OK:dup"   ya existía (reenvío): la estación lo da por enviado
//              "ERROR:<motivo>" con código HTTP 4xx/5xx
//
// Compatible con PHP 5.6 en adelante. Completar la configuración en el
// servidor; NO subir este archivo a git con las credenciales reales.

// ── Configuración ─────────────────────────────────────────────
define('DB_HOST', 'localhost');
define('DB_NAME', 'COMPLETAR_BASE');
define('DB_USER', 'COMPLETAR_USUARIO');   // idealmente un usuario con solo INSERT en la tabla
define('DB_PASS', 'COMPLETAR_CLAVE');
define('TABLA',   'mediciones_wifi_prueba');
define('TOKEN',   'COMPLETAR_TOKEN_LARGO_Y_ALEATORIO');  // el mismo que DATA_UPLOAD_TOKEN
define('OFFSET_LOCAL', 10800);            // Paraguay UTC-3

header('Content-Type: text/plain; charset=utf-8');

function responder($codigo, $texto) {
    http_response_code($codigo);
    echo $texto;
    exit;
}

function campo($nombre) {
    return isset($_POST[$nombre]) ? trim((string)$_POST[$nombre]) : '';
}

if ($_SERVER['REQUEST_METHOD'] !== 'POST') {
    responder(405, 'ERROR:metodo');
}
if (!hash_equals(TOKEN, campo('token'))) {
    responder(403, 'ERROR:token');
}

$estacion = campo('estacion');
$ts       = filter_var(campo('ts'), FILTER_VALIDATE_INT,
                       array('options' => array('min_range' => 1704067200, 'max_range' => 4102444799)));
$lluvia   = filter_var(campo('lluvia'), FILTER_VALIDATE_FLOAT);
$nivel    = filter_var(campo('nivel'), FILTER_VALIDATE_FLOAT);

if (!preg_match('/^[A-Za-z0-9 _.\-]{1,64}$/', $estacion) ||
    $ts === false || $lluvia === false || $nivel === false) {
    responder(400, 'ERROR:datos');
}

// Diagnóstico opcional del ESP (si falta o es inválido se guarda NULL)
$up       = filter_var(campo('up'), FILTER_VALIDATE_INT, array('options' => array('min_range' => 0)));
$heap     = filter_var(campo('heap'), FILTER_VALIDATE_INT, array('options' => array('min_range' => 0)));
$reinicio = substr(preg_replace('/[^A-Z_]/', '', campo('reinicio')), 0, 16);

try {
    $pdo = new PDO('mysql:host=' . DB_HOST . ';dbname=' . DB_NAME . ';charset=utf8mb4',
                   DB_USER, DB_PASS, array(PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION));
    $st = $pdo->prepare('INSERT IGNORE INTO `' . TABLA . '` ' .
                        '(estacion, ts_unix, fecha_local, lluvia_mm, nivel_m, uptime_s, heap_libre, reinicio) ' .
                        'VALUES (?, ?, ?, ?, ?, ?, ?, ?)');
    $st->execute(array($estacion, $ts, gmdate('Y-m-d H:i:s', $ts - OFFSET_LOCAL), $lluvia, $nivel,
                       $up === false ? null : $up,
                       $heap === false ? null : $heap,
                       $reinicio === '' ? null : $reinicio));

    if ($st->rowCount() === 0) {
        responder(200, 'OK:dup');
    }
    responder(200, 'OK:' . $pdo->lastInsertId());
} catch (PDOException $e) {
    error_log('insertarDato.php: ' . $e->getMessage());
    responder(500, 'ERROR:db');
}
