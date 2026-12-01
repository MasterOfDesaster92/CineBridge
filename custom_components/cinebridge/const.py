"""Konstanten der CineBridge-Integration."""

from __future__ import annotations

DOMAIN = "cinebridge"

PROTOCOL_VERSION = 1
DEFAULT_PORT = 8765

CONF_TOKEN = "token"
CONF_CATEGORIES = "categories"
CONF_MADVR_GROUP = "madvr_group"

DEFAULT_CATEGORIES = ["EINFACHE KONFIGURATION"]

# Anzeigename der „Automatisch“-Option im madVR-Bildformat-Select.
AUTO_OPTION = "Automatisch"

# Verbindungsparameter (Sekunden)
CONNECT_TIMEOUT = 10
FIRST_STATE_TIMEOUT = 15
COMMAND_TIMEOUT = 10
PING_INTERVAL = 30
PONG_TIMEOUT = 10
BACKOFF_MIN = 1
BACKOFF_MAX = 60

SECTION_MADVR = "madvr"
SECTION_RESHADE = "reshade"

SERVICE_SET_SHADER_VALUE = "set_shader_value"
SERVICE_SET_TECHNIQUE = "set_technique"
SERVICE_SAVE_PRESET = "save_preset"
SERVICE_MADVR_SET_ZOOM = "madvr_set_zoom"
SERVICE_MADVR_OSD_MESSAGE = "madvr_osd_message"
SERVICE_SEND_KEY = "send_key"
