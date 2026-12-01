"""Push-Coordinator: hält den Companion-Zustand und verteilt Änderungen an die Entitäten."""

from __future__ import annotations

import logging
from typing import Any

from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator

from .client import CineBridgeClient
from .const import DOMAIN
from .state import apply_patch

_LOGGER = logging.getLogger(__name__)

type CineBridgeConfigEntry = ConfigEntry[CineBridgeCoordinator]


class CineBridgeCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """Kein Polling: Daten kommen per WebSocket (`state`, `patch`)."""

    config_entry: CineBridgeConfigEntry

    def __init__(self, hass: HomeAssistant, entry: CineBridgeConfigEntry) -> None:
        super().__init__(hass, _LOGGER, config_entry=entry, name=DOMAIN, update_interval=None)
        self.client: CineBridgeClient | None = None
        self.connected = False
        self.companion_id: str = entry.unique_id or entry.entry_id
        self._uniforms: dict[str, dict[str, Any]] = {}
        self._techniques: dict[str, dict[str, Any]] = {}
        self.data = {}

    # --- Zustandszugriff -------------------------------------------------

    def section(self, name: str) -> dict[str, Any]:
        return self.data.get(name) or {}

    def uniform(self, uniform_id: str) -> dict[str, Any] | None:
        return self._uniforms.get(uniform_id)

    def technique(self, tech_id: str) -> dict[str, Any] | None:
        return self._techniques.get(tech_id)

    @property
    def uniforms(self) -> list[dict[str, Any]]:
        return list(self._uniforms.values())

    @property
    def techniques(self) -> list[dict[str, Any]]:
        return list(self._techniques.values())

    @property
    def categories(self) -> list[str]:
        """Alle in den Uniforms vorkommenden Kategorien (sortiert, ohne leere)."""
        return sorted({u.get("category") or "" for u in self._uniforms.values()} - {""})

    def _reindex(self) -> None:
        reshade = self.section("reshade")
        self._uniforms = {u["id"]: u for u in reshade.get("uniforms") or [] if "id" in u}
        self._techniques = {t["id"]: t for t in reshade.get("techniques") or [] if "id" in t}

    # --- Eingehende Nachrichten -------------------------------------------

    @callback
    def handle_message(self, msg: dict[str, Any]) -> None:
        mtype = msg.get("type")
        if mtype == "state" and isinstance(msg.get("state"), dict):
            self.data = msg["state"]
            self._reindex()
            self.connected = True
            if self.client:
                self.client.signal_first_state()
        elif mtype == "patch":
            reindex = False
            for op in msg.get("ops") or []:
                if not apply_patch(self.data, op):
                    _LOGGER.debug("Patch ignoriert: %s", op.get("path"))
                elif op.get("path") in ("reshade", "madvr"):
                    reindex = True
            if reindex:
                self._reindex()
        else:
            return
        self.async_set_updated_data(self.data)

    @callback
    def handle_disconnect(self) -> None:
        if self.connected:
            _LOGGER.info("CineBridge-Verbindung verloren, Entitäten sind nicht verfügbar")
        self.connected = False
        self.async_update_listeners()

    @callback
    def handle_auth_failed(self) -> None:
        self.connected = False
        self.async_update_listeners()
        self.config_entry.async_start_reauth(self.hass)

    @callback
    def apply_local(self, path: str, value: Any) -> None:
        """Zurückgelesenen Wert aus einem `result` sofort übernehmen."""
        if apply_patch(self.data, {"path": path, "value": value}):
            self.async_set_updated_data(self.data)

    async def _async_update_data(self) -> dict[str, Any]:  # pragma: no cover - kein Polling
        return self.data
