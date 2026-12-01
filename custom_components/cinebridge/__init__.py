"""CineBridge – madVR und ReShade über Home Assistant steuern."""

from __future__ import annotations

import asyncio
import logging

from homeassistant.const import CONF_HOST, CONF_PORT, Platform
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryAuthFailed, ConfigEntryNotReady
from homeassistant.helpers import config_validation as cv, device_registry as dr, entity_registry as er
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.typing import ConfigType

from . import const
from .client import CannotConnect, CineBridgeClient, InvalidAuth
from .const import CONF_TOKEN, DOMAIN
from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import device_info, enabled_categories
from .services import async_setup_services

_LOGGER = logging.getLogger(__name__)

PLATFORMS = [
    Platform.BINARY_SENSOR,
    Platform.BUTTON,
    Platform.NUMBER,
    Platform.SELECT,
    Platform.SENSOR,
    Platform.SWITCH,
]

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    async_setup_services(hass)
    return True


async def async_setup_entry(hass: HomeAssistant, entry: CineBridgeConfigEntry) -> bool:
    coordinator = CineBridgeCoordinator(hass, entry)
    client = CineBridgeClient(
        async_get_clientsession(hass),
        entry.data[CONF_HOST],
        entry.data[CONF_PORT],
        entry.data[CONF_TOKEN],
        on_message=coordinator.handle_message,
        on_disconnect=coordinator.handle_disconnect,
        on_auth_failed=coordinator.handle_auth_failed,
    )
    coordinator.client = client
    first_state = client.start()
    try:
        async with asyncio.timeout(const.FIRST_STATE_TIMEOUT):
            await first_state
    except InvalidAuth as err:
        await client.stop()
        raise ConfigEntryAuthFailed from err
    except (CannotConnect, TimeoutError) as err:
        await client.stop()
        raise ConfigEntryNotReady(f"CineBridge nicht erreichbar: {err}") from err
    except BaseException:
        await client.stop()
        raise

    entry.runtime_data = coordinator
    # Hauptgerät zuerst anlegen, damit `via_device` der Untergeräte existiert.
    dr.async_get(hass).async_get_or_create(
        config_entry_id=entry.entry_id, **device_info(coordinator, None)
    )
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    entry.async_on_unload(entry.add_update_listener(_async_options_updated))
    return True


async def async_unload_entry(hass: HomeAssistant, entry: CineBridgeConfigEntry) -> bool:
    unloaded = await hass.config_entries.async_unload_platforms(entry, PLATFORMS)
    if unloaded and entry.runtime_data.client:
        await entry.runtime_data.client.stop()
    return unloaded


async def _async_options_updated(hass: HomeAssistant, entry: CineBridgeConfigEntry) -> None:
    """Neue Kategorien: bisher vom System deaktivierte Entitäten aktivieren, dann neu laden."""
    coordinator = entry.runtime_data
    categories = enabled_categories(entry)
    registry = er.async_get(hass)
    prefix = f"{coordinator.companion_id}_reshade_"
    uniforms = {
        f"{prefix}{u['effect']}_{u['name']}": u.get("category") or "" for u in coordinator.uniforms
    }
    for ent in er.async_entries_for_config_entry(registry, entry.entry_id):
        if (
            ent.disabled_by is er.RegistryEntryDisabler.INTEGRATION
            and uniforms.get(ent.unique_id) in categories
        ):
            registry.async_update_entity(ent.entity_id, disabled_by=None)
    await hass.config_entries.async_reload(entry.entry_id)
