"""Dienste `cinebridge.*` und gemeinsame Befehlsausführung."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigEntryState
from homeassistant.core import HomeAssistant, ServiceCall
from homeassistant.exceptions import HomeAssistantError, ServiceValidationError
from homeassistant.helpers import config_validation as cv

from . import const
from .client import CommandError
from .coordinator import CineBridgeCoordinator

ATTR_ENTRY = "config_entry_id"

_TARGET = {vol.Optional(ATTR_ENTRY): cv.string}

SET_SHADER_VALUE_SCHEMA = vol.Schema(
    {
        **_TARGET,
        vol.Optional("uniform"): cv.string,
        vol.Optional("effect"): cv.string,
        vol.Optional("name"): cv.string,
        vol.Required("value"): vol.Any(bool, vol.Coerce(float), [vol.Any(bool, vol.Coerce(float))]),
    }
)
SET_TECHNIQUE_SCHEMA = vol.Schema(
    {
        **_TARGET,
        vol.Optional("technique"): cv.string,
        vol.Optional("effect"): cv.string,
        vol.Optional("name"): cv.string,
        vol.Required("enabled"): cv.boolean,
    }
)
SAVE_PRESET_SCHEMA = vol.Schema({**_TARGET})
SET_ZOOM_SCHEMA = vol.Schema(
    {
        **_TARGET,
        vol.Optional("mode"): cv.string,
        vol.Optional("factor_x"): vol.Coerce(float),
        vol.Optional("factor_y"): vol.Coerce(float),
        vol.Optional("align_x"): vol.Coerce(float),
        vol.Optional("align_y"): vol.Coerce(float),
        vol.Optional("offset_x"): vol.Coerce(float),
        vol.Optional("offset_y"): vol.Coerce(float),
        vol.Optional("ar_override"): vol.Coerce(float),
    }
)
OSD_SCHEMA = vol.Schema(
    {
        **_TARGET,
        vol.Required("text"): cv.string,
        vol.Optional("duration_ms", default=3000): vol.All(vol.Coerce(int), vol.Range(min=100, max=60000)),
    }
)
SEND_KEY_SCHEMA = vol.Schema({**_TARGET, vol.Required("keys"): cv.string})


async def async_run_command(coordinator: CineBridgeCoordinator, cmd: str, **params: Any) -> Any:
    """Befehl an den Companion; Fehler werden zu übersetzbaren HA-Fehlern."""
    if coordinator.client is None:
        raise HomeAssistantError(translation_domain=const.DOMAIN, translation_key="not_connected")
    try:
        return await coordinator.client.send_command(cmd, **params)
    except CommandError as err:
        key = "not_connected" if err.error == "not_connected" else "command_failed"
        raise HomeAssistantError(
            translation_domain=const.DOMAIN,
            translation_key=key,
            translation_placeholders={"error": err.error, "cmd": cmd},
        ) from err


def _coordinator(hass: HomeAssistant, call: ServiceCall) -> CineBridgeCoordinator:
    entries = [
        e
        for e in hass.config_entries.async_entries(const.DOMAIN)
        if e.state is ConfigEntryState.LOADED
    ]
    if entry_id := call.data.get(ATTR_ENTRY):
        entries = [e for e in entries if e.entry_id == entry_id]
        if not entries:
            raise ServiceValidationError(
                translation_domain=const.DOMAIN, translation_key="entry_not_found"
            )
    if len(entries) != 1:
        raise ServiceValidationError(
            translation_domain=const.DOMAIN,
            translation_key="entry_not_found" if not entries else "multiple_entries",
        )
    return entries[0].runtime_data


def _joined_id(call: ServiceCall, joined_key: str) -> str:
    """`effect::name` aus fertiger ID oder aus `effect` + `name`."""
    if joined := call.data.get(joined_key):
        return joined
    if call.data.get("effect") and call.data.get("name"):
        return f"{call.data['effect']}::{call.data['name']}"
    raise ServiceValidationError(translation_domain=const.DOMAIN, translation_key="id_missing")


def async_setup_services(hass: HomeAssistant) -> None:
    """Registriert die Dienste (einmal je HA-Start)."""

    async def set_shader_value(call: ServiceCall) -> None:
        coord = _coordinator(hass, call)
        await async_run_command(
            coord,
            "reshade.set_uniform",
            id=_joined_id(call, "uniform"),
            value=call.data["value"],
        )

    async def set_technique(call: ServiceCall) -> None:
        coord = _coordinator(hass, call)
        await async_run_command(
            coord,
            "reshade.set_technique",
            id=_joined_id(call, "technique"),
            enabled=call.data["enabled"],
        )

    async def save_preset(call: ServiceCall) -> None:
        await async_run_command(_coordinator(hass, call), "reshade.save_preset")

    async def madvr_set_zoom(call: ServiceCall) -> None:
        params = {k: v for k, v in call.data.items() if k != ATTR_ENTRY}
        await async_run_command(_coordinator(hass, call), "madvr.set_zoom", **params)

    async def madvr_osd_message(call: ServiceCall) -> None:
        await async_run_command(
            _coordinator(hass, call),
            "madvr.osd_message",
            text=call.data["text"],
            ms=call.data["duration_ms"],
        )

    async def send_key(call: ServiceCall) -> None:
        await async_run_command(_coordinator(hass, call), "send_key", keys=call.data["keys"])

    for name, handler, schema in (
        (const.SERVICE_SET_SHADER_VALUE, set_shader_value, SET_SHADER_VALUE_SCHEMA),
        (const.SERVICE_SET_TECHNIQUE, set_technique, SET_TECHNIQUE_SCHEMA),
        (const.SERVICE_SAVE_PRESET, save_preset, SAVE_PRESET_SCHEMA),
        (const.SERVICE_MADVR_SET_ZOOM, madvr_set_zoom, SET_ZOOM_SCHEMA),
        (const.SERVICE_MADVR_OSD_MESSAGE, madvr_osd_message, OSD_SCHEMA),
        (const.SERVICE_SEND_KEY, send_key, SEND_KEY_SCHEMA),
    ):
        hass.services.async_register(const.DOMAIN, name, handler, schema=schema)
