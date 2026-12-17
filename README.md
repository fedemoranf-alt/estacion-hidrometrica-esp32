# Firmware ESP32-S3 para estaciones de nivel de agua y lluvia

Firmware en **ESP-IDF v6.1** para una placa con ESP32-S3 que:

- lee un sensor de **nivel** y un pluviómetro por **RS485 / Modbus RTU**,
- guarda cada medición en una **microSD**,
- la envía por **WiFi** a un servidor propio, con un **DTU celular** por RS485 de respaldo,
- y saca **fotos** de una cámara IP de la misma red WiFi (opcional).

Se desarrolló para la estación del arroyo Mburicao y está pensado para reutilizarse en otras estaciones. Todo lo propio de cada estación (WiFi, servidor, cámara) va en un archivo que **no se sube a git**.

## Contenido

| Carpeta | Qué tiene |
|---|---|
| [`esp32s3_lluvia_nivel/`](esp32s3_lluvia_nivel/) | El proyecto de ESP-IDF. **La documentación técnica está en su [README](esp32s3_lluvia_nivel/README.md)**: hardware, configuración, flujo de operación, archivos de la SD y eventos de `errors.csv` |
| [`esp32s3_lluvia_nivel/campo/`](esp32s3_lluvia_nivel/campo/) | Scripts de PowerShell para trabajar en la estación: ver la consola sin reiniciar el ESP, respaldar la flash, copiar la SD, grabar y volver atrás |
| [`esp32s3_lluvia_nivel/LABORATORIO.md`](esp32s3_lluvia_nivel/LABORATORIO.md) | Cómo probar el firmware en el laboratorio, con sensores simulados y un receptor local |
| [`servidor/`](servidor/) | Ejemplo de PHP que recibe las mediciones con token, receptor de prueba en Python y consultas SQL |

## Para usarlo en otra estación

1. **Instalar ESP-IDF v6.1** con el instalador oficial de Espressif (EIM).
2. **Clonar el repositorio en una ruta sin espacios**, por ejemplo `C:\dev\`. ESP-IDF no compila en rutas con espacios.
3. **Crear `camera_config.h`** a partir de la plantilla y completarlo con los datos de la estación:

   ```powershell
   cd esp32s3_lluvia_nivel
   copy main\camera_config.h.example main\camera_config.h
   ```

   Tiene el WiFi, la URL del servidor, la cámara y el nombre de la estación. Está en `.gitignore`: **nunca subirlo**.
4. **Revisar los sensores** en [`components/config/rs485_config.h`](esp32s3_lluvia_nivel/components/config/rs485_config.h): Slave ID, registros y baudios de cada sensor Modbus, y los pines si la placa es otra.
5. **Revisar las opciones** con `idf.py menuconfig` → *Estacion Mburicao*: período de medición, envío por WiFi y DTU.
6. **Compilar:**

   ```powershell
   idf.py set-target esp32s3
   idf.py build
   ```

7. **Grabar** con los scripts de `campo/` (ver el [README del proyecto](esp32s3_lluvia_nivel/README.md#scripts-de-campo)).

## El servidor

Por WiFi, el firmware hace el mismo POST que el DTU:

```
POST <URL_DATOS_DTU>
Content-Type: application/x-www-form-urlencoded

d=<unix>,<lluvia_mm>,<nivel_m>
```

- `<unix>` es la hora de la medición, en segundos Unix.
- Un sensor sin lectura válida va como `-1.0`.
- El servidor tiene que responder **HTTP 200 con un texto que empiece con `OK`**. Cualquier otra respuesta cuenta como fallo: el dato se manda por el DTU y, si también falla, queda en la cola de la SD y se reintenta.

**Recomendación:** que el servidor no acepte datos de cualquiera. [`servidor/insertarDato.php`](servidor/insertarDato.php) es un ejemplo de receptor que exige un token (`DATA_UPLOAD_TOKEN` en `camera_config.h`) y descarta los duplicados. Además:

- usar un usuario de MySQL que solo pueda insertar en la tabla de mediciones;
- no exponer el puerto de MySQL (3306) a internet;
- usar HTTPS si el servidor lo permite (el firmware ya trae los certificados raíz).

## Seguridad

- `camera_config.h` y `config_lab.h` tienen claves: están en `.gitignore` y no deben subirse ni pegarse en chats o issues.
- Si una clave llega a subirse a un repositorio público, **hay que cambiarla**. Borrarla del historial no alcanza: otros pueden haberla copiado.

## Licencia

[MIT](LICENSE).
