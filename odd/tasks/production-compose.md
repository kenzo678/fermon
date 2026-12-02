# Feature: production-compose

> Estado: **terminado** (2026-12-02). Rama `feat/production-compose`.

## Objetivo
Un compose de producción para desplegar Fermon de verdad: sin servidores de desarrollo, con HTTPS y
sin exponer la base, la API ni el frontend directamente.

## Decisiones
- Archivo aparte, `docker-compose.prod.yml`, con `name: fermon-prod` (volúmenes propios; puede convivir
  con el stack de desarrollo) y `--env-file .env.prod`. `.gitignore` ahora ignora `.env.*` salvo
  `.env.example`: antes solo ignoraba `.env` y un `.env.prod` se habría podido commitear.
- Imágenes `prod` existentes (backend sin `--reload` y con usuario `app`; frontend con nginx), frontend
  compilado con `VITE_API_URL=/api`: misma origen, como el stack e2e.
- **Caddy** es el único servicio con puertos (80, 443 TCP y UDP): HTTPS automático (`FERMON_TLS`:
  `internal` o un email para Let's Encrypt), redirección HTTP→HTTPS, `handle_path /api/*` → API
  (quita el prefijo, incluidos los WebSocket), el resto → frontend. `admin off`.
- `/api/docs`, `/api/redoc`, `/api/openapi.json` → 404 en Caddy (deuda de seguridad: la API los publica).
  Tiene que ser un bloque `handle` propio: Caddy ordena las directivas sueltas y `respond` corría
  **después** de `handle_path` (la primera prueba dio 200; ver Progreso).
- Cabeceras: `X-Content-Type-Options`, `X-Frame-Options DENY`, `Referrer-Policy`, sin `Server`. Sin
  HSTS: con la CA interna haría imposible aceptar el aviso de certificado; agregarlo con Let's Encrypt.
- `SESSION_COOKIE_SECURE=true`, `CORS_ORIGINS=https://${FERMON_DOMAIN}`.
- `FORWARDED_ALLOW_IPS=*` en la API: uvicorn toma la IP del cliente de `X-Forwarded-For`, que Caddy
  reemplaza. Sin esto, todos los clientes serían la IP de Caddy y el límite de logins por IP los
  bloquearía juntos. Seguro porque la API no se publica.
- `DATABASE_URL` se arma con `POSTGRES_PASSWORD` (una sola variable; debe ser alfanumérica).
- Variables obligatorias con `${VAR:?}`: el stack no arranca sin dominio ni contraseñas.
- `restart: unless-stopped` y logs `json-file` rotados (10 MB × 5).
- Fuera de alcance: retención/compresión TimescaleDB, respaldos programados, TLS en MQTT, deuda de
  seguridad de la API.

## Tareas
- [x] T1 — `docker-compose.prod.yml`, `caddy/Caddyfile`, `.gitignore`.
- [x] T2 — Prueba de punta a punta en la máquina de desarrollo con secretos descartables.
- [x] T3 — README («Producción»), AGENTS.md, ESTADO.

## Criterios de aceptación
- Solo 80/443 (Caddy) y el broker en `MQTT_BIND_ADDRESS` publicados.
- HTTPS sirve el panel y la API; HTTP redirige; docs de la API 404.
- Login con cookie `Secure`; la sesión funciona en la API y en el WebSocket (`wss`).
- Una lectura MQTT llega a la base, a la API y en vivo al WebSocket.

## Progreso
Prueba con `FERMON_DOMAIN=localhost`, `FERMON_TLS=internal`, `MQTT_BIND_ADDRESS=127.0.0.1` y
contraseñas aleatorias en un `.env.prodtest` ignorado (borrado al final, con `down -v --rmi local`):
- `caddy validate`: configuración válida. Compose `config -q` sin errores.
- Puertos publicados: Caddy 80/443 (TCP y UDP) y `127.0.0.1:1883`; base, API y frontend sin publicar.
- `alembic upgrade head` → `0009 (head)`; el ingestor esperó la migración y se suscribió como
  `fermon-ingestor`. Admin creado con la contraseña por variable de entorno.
- `/` 200 (`<title>Fermon</title>`), `/batches` 200 (SPA), `/api/health` `{"status":"ok"}`,
  `http://` → 308 a `https://`, `/api/tanks` sin sesión 401, login 200 con
  `Set-Cookie: …; HttpOnly; Max-Age=28800; Path=/; SameSite=lax; Secure`, `/api/tanks` con sesión 200.
- **Falla encontrada y corregida:** `/api/docs`, `/api/redoc` y `/api/openapi.json` daban 200 (Swagger
  real): `respond` corría después de `handle_path`. Con `handle @apidocs { respond 404 }` → 404 los
  cuatro (`/api/docs/` incluido); `/assets/nothing.js` 404.
- Lectura publicada por MQTT como `fermon-simulator` → aparece en `GET /api/tanks`; con un WebSocket
  `wss://localhost/api/ws/tanks/<id>` abierto (cookie y `Origin` correctos) llega en vivo. Sin sesión →
  4401; `Origin` ajeno → 4403.
- La API registra la IP del cliente (`172.19.0.1`), no la de Caddy (`172.19.0.7`).
- API e ingestor corren como `app`; el bundle usa `/api` y no contiene `localhost:8000`; sin aviso de
  cookie insegura (sí el esperado de `DEVICE_API_KEYS` vacía).
- No probado: Let's Encrypt (requiere dominio público) ni un servidor distinto de la PC de desarrollo.
