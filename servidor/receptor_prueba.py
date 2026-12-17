#!/usr/bin/env python3
"""Receptor de prueba para el canal WiFi de la estación (solo laboratorio).

Imita a insertarDato.php: recibe POST con estacion, ts, lluvia, nivel y token
(y opcionalmente up, heap y reinicio, el diagnóstico del ESP),
guarda en SQLite sin duplicados y responde "OK:<id>", "OK:dup" o "ERROR:<motivo>".

Uso:
    python receptor_prueba.py                     # puerto 8080, token "prueba-lab"
    python receptor_prueba.py --error-prob 0.3    # 30 % de respuestas ERROR (probar la cola)
    python receptor_prueba.py --demora 12         # responde tarde (probar el timeout de 10 s)

Para simular una caída del servidor, cortarlo con Ctrl+C y volver a lanzarlo.
Solo usa la biblioteca estándar de Python.
"""
import argparse
import random
import socket
import sqlite3
import sys
import threading
import time
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs

PARAGUAY = timezone(timedelta(hours=-3))
CAMPOS = ("estacion", "ts", "lluvia", "nivel", "token", "up", "heap", "reinicio")


def ip_local() -> str:
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))  # no envía nada; solo elige la interfaz
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def crear_handler(args, db: sqlite3.Connection, lock: threading.Lock):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *a):  # silenciar el log por defecto
            pass

        def responder(self, codigo: int, texto: str):
            cuerpo = texto.encode()
            self.send_response(codigo)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(cuerpo)))
            self.end_headers()
            self.wfile.write(cuerpo)

        def do_GET(self):
            with lock:
                filas = db.execute(
                    "SELECT id, estacion, fecha_local, lluvia_mm, nivel_m, uptime_s, heap_libre, reinicio, recibido "
                    "FROM mediciones ORDER BY ts_unix DESC LIMIT 30").fetchall()
                arranques = db.execute("SELECT estacion, uptime_s FROM mediciones "
                                       "WHERE uptime_s IS NOT NULL ORDER BY id").fetchall()
                heap = db.execute("SELECT MIN(heap_libre), MAX(heap_libre) FROM mediciones").fetchone()
                todos = db.execute("SELECT estacion, ts_unix FROM mediciones "
                                   "ORDER BY estacion, ts_unix").fetchall()
            # Hueco = dos mediciones seguidas separadas por más de 1,5 periodos
            huecos = []
            for (e1, t1), (e2, t2) in zip(todos, todos[1:]):
                if e1 == e2 and t2 - t1 > args.periodo * 1.5:
                    desde = datetime.fromtimestamp(t1, PARAGUAY).strftime("%Y-%m-%d %H:%M")
                    huecos.append(f"  {e1}: {desde} -> faltan {round((t2 - t1) / args.periodo) - 1} mediciones")
            # Reinicio = el uptime de un envío es menor que el del envío anterior
            reinicios = sum(1 for (e1, u1), (e2, u2) in zip(arranques, arranques[1:])
                            if e1 == e2 and u2 < u1)
            lineas = [f"Total: {len(todos)} mediciones, {len(huecos)} huecos (periodo {args.periodo} s), "
                      f"{reinicios} reinicios, heap min/max: {heap[0]}/{heap[1]}"]
            lineas += huecos[-20:]
            lineas += ["", "id | estacion | fecha_local | lluvia | nivel | uptime_s | heap | reinicio | recibido"]
            lineas += [" | ".join(str(c) for c in f) for f in filas]
            self.responder(200, "\n".join(lineas) + "\n")

        def do_POST(self):
            largo = int(self.headers.get("Content-Length") or 0)
            datos = parse_qs(self.rfile.read(largo).decode("utf-8", "replace"))
            campos = {k: (datos.get(k) or [""])[0] for k in CAMPOS}
            hora = datetime.now().strftime("%H:%M:%S")

            if args.demora:
                time.sleep(args.demora)

            if campos["token"] != args.token:
                print(f"{hora}  RECHAZADO token incorrecto desde {self.client_address[0]}")
                return self.responder(403, "ERROR:token")
            try:
                ts = int(campos["ts"])
                lluvia = float(campos["lluvia"])
                nivel = float(campos["nivel"])
            except ValueError:
                print(f"{hora}  RECHAZADO datos invalidos: {campos}")
                return self.responder(400, "ERROR:datos")
            if args.error_prob and random.random() < args.error_prob:
                print(f"{hora}  ERROR simulado para ts={ts}")
                return self.responder(200, "ERROR:simulado")

            fecha_local = datetime.fromtimestamp(ts, PARAGUAY).strftime("%Y-%m-%d %H:%M:%S")
            up = int(campos["up"]) if campos["up"].isdigit() else None
            heap = int(campos["heap"]) if campos["heap"].isdigit() else None
            reinicio = campos["reinicio"] or None
            with lock:
                cur = db.execute(
                    "INSERT OR IGNORE INTO mediciones (estacion, ts_unix, fecha_local, lluvia_mm, nivel_m, "
                    "uptime_s, heap_libre, reinicio) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                    (campos["estacion"], ts, fecha_local, lluvia, nivel, up, heap, reinicio))
                db.commit()
                nuevo = cur.rowcount == 1
                rid = cur.lastrowid
            if nuevo:
                print(f"{hora}  OK  {campos['estacion']}  {fecha_local}  lluvia={lluvia}  nivel={nivel}  "
                      f"up={'-' if up is None else up}s heap={heap or '-'} reinicio={reinicio or '-'}  (id {rid})")
                return self.responder(200, f"OK:{rid}")
            print(f"{hora}  DUPLICADO  {campos['estacion']}  {fecha_local}")
            return self.responder(200, "OK:dup")

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--puerto", type=int, default=8080)
    ap.add_argument("--token", default="prueba-lab")
    ap.add_argument("--db", default=str(Path(__file__).with_name("mediciones_prueba.db")))
    ap.add_argument("--error-prob", type=float, default=0.0, help="probabilidad de responder ERROR")
    ap.add_argument("--demora", type=float, default=0.0, help="segundos de demora antes de responder")
    ap.add_argument("--periodo", type=int, default=60, help="periodo esperado, para detectar huecos")
    args = ap.parse_args()
    sys.stdout.reconfigure(line_buffering=True)

    db = sqlite3.connect(args.db, check_same_thread=False)
    db.execute("""CREATE TABLE IF NOT EXISTS mediciones (
        id INTEGER PRIMARY KEY AUTOINCREMENT,
        estacion TEXT NOT NULL,
        ts_unix INTEGER NOT NULL,
        fecha_local TEXT NOT NULL,
        lluvia_mm REAL NOT NULL,
        nivel_m REAL NOT NULL,
        uptime_s INTEGER,
        heap_libre INTEGER,
        reinicio TEXT,
        recibido TEXT NOT NULL DEFAULT (datetime('now', 'localtime')),
        UNIQUE (estacion, ts_unix))""")
    db.commit()

    servidor = ThreadingHTTPServer(("0.0.0.0", args.puerto), crear_handler(args, db, threading.Lock()))
    url = f"http://{ip_local()}:{args.puerto}/insertarDato.php"
    print(f"Receptor de prueba escuchando. En config_lab.h usar:\n"
          f'  #define DATA_UPLOAD_URL    "{url}"\n'
          f'  #define DATA_UPLOAD_TOKEN  "{args.token}"\n'
          f"Ultimas mediciones y huecos en el navegador: http://localhost:{args.puerto}/\n"
          f"Base de datos: {args.db}   (Ctrl+C para cortar)\n")
    try:
        servidor.serve_forever()
    except KeyboardInterrupt:
        print("\nReceptor detenido.")


if __name__ == "__main__":
    main()
