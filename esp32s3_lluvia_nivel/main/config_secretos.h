#pragma once

// Punto único de entrada a la configuración con credenciales.
// Estación: camera_config.h. Laboratorio: config_lab.h (ver Kconfig).

#include "sdkconfig.h"

#if CONFIG_ESTACION_MODO_LAB
#  if __has_include("config_lab.h")
#    include "config_lab.h"
#  else
#    error "Modo laboratorio: copiar main/config_lab.h.example a main/config_lab.h y completarlo"
#  endif
#else
#  include "camera_config.h"
#endif

#ifndef NOMBRE_ESTACION
#define NOMBRE_ESTACION "estacion"
#endif

// Opción "WiFi como DTU": mismo POST (d=unix,lluvia,nivel) al PHP del DTU.
// La URL real va en camera_config.h (URL_DATOS_DTU), que no se sube a git;
// la de menuconfig queda como alternativa y por defecto es solo un ejemplo.
#if CONFIG_ESTACION_WIFI_COMO_DTU && !defined(DATA_UPLOAD_URL)
#  ifdef URL_DATOS_DTU
#    define DATA_UPLOAD_URL URL_DATOS_DTU
#  else
#    define DATA_UPLOAD_URL CONFIG_ESTACION_WIFI_URL_DTU
#  endif
#  define DATA_UPLOAD_FORMATO_DTU 1
#endif

// Canal WiFi de datos: activo solo si está habilitado y hay URL configurada
#if CONFIG_ESTACION_ENVIO_WIFI && defined(DATA_UPLOAD_URL)
#define ENVIO_WIFI_ACTIVO 1
#else
#define ENVIO_WIFI_ACTIVO 0
#endif

#ifndef DATA_UPLOAD_TOKEN
#define DATA_UPLOAD_TOKEN ""
#endif

#if CONFIG_ESTACION_ENVIO_DTU
#define ENVIO_DTU_ACTIVO 1
#else
#define ENVIO_DTU_ACTIVO 0
#endif

#if !ENVIO_WIFI_ACTIVO && !ENVIO_DTU_ACTIVO
#error "Sin canal de envio: definir DATA_UPLOAD_URL o habilitar el DTU en menuconfig"
#endif

// Cámara: solo si hay una IP configurada
#ifdef CAMERA_IP
#define CAMARA_ACTIVA 1
#else
#define CAMARA_ACTIVA 0
#endif
