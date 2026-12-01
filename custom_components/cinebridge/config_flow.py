"""Config-Flow: Zeroconf-Erkennung, manuelle Eingabe, Reauth, Neukonfiguration, Optionen."""

from __future__ import annotations

from collections.abc import Mapping
import logging
from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigFlow, ConfigFlowResult, OptionsFlow
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.core import callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.selector import (
    SelectSelector,
    SelectSelectorConfig,
    SelectSelectorMode,
    TextSelector,
    TextSelectorConfig,
    TextSelectorType,
)
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .client import CannotConnect, InvalidAuth, async_host_reachable, async_validate
from .const import (
    CONF_CATEGORIES,
    CONF_MADVR_GROUP,
    CONF_TOKEN,
    DEFAULT_CATEGORIES,
    DEFAULT_PORT,
    DOMAIN,
)
from .coordinator import CineBridgeConfigEntry

_LOGGER = logging.getLogger(__name__)

_TOKEN = TextSelector(TextSelectorConfig(type=TextSelectorType.PASSWORD))


def _user_schema(host: str = "", port: int = DEFAULT_PORT, token: str = "") -> vol.Schema:
    return vol.Schema(
        {
            vol.Required(CONF_HOST, default=host): str,
            vol.Required(CONF_PORT, default=port): vol.All(vol.Coerce(int), vol.Range(1, 65535)),
            vol.Required(CONF_TOKEN, default=token): _TOKEN,
        }
    )


class CineBridgeConfigFlow(ConfigFlow, domain=DOMAIN):
    VERSION = 1

    def __init__(self) -> None:
        self._host: str = ""
        self._port: int = DEFAULT_PORT

    async def _validate(self, host: str, port: int, token: str) -> dict[str, Any]:
        return await async_validate(async_get_clientsession(self.hass), host, port, token)

    # --- manuell -----------------------------------------------------------

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                info = await self._validate(
                    user_input[CONF_HOST], user_input[CONF_PORT], user_input[CONF_TOKEN]
                )
            except CannotConnect:
                errors["base"] = "cannot_connect"
            except InvalidAuth:
                errors["base"] = "invalid_auth"
            except Exception:  # noqa: BLE001
                _LOGGER.exception("Unerwarteter Fehler im Config-Flow")
                errors["base"] = "unknown"
            else:
                await self.async_set_unique_id(info["companion_id"])
                self._abort_if_unique_id_configured(
                    updates={CONF_HOST: user_input[CONF_HOST], CONF_PORT: user_input[CONF_PORT]}
                )
                return self.async_create_entry(
                    title=user_input[CONF_HOST], data=dict(user_input)
                )
        return self.async_show_form(
            step_id="user",
            data_schema=self.add_suggested_values_to_schema(
                _user_schema(), user_input
            ),
            errors=errors,
        )

    # --- Zeroconf ----------------------------------------------------------

    @staticmethod
    def _candidate_hosts(discovery_info: ZeroconfServiceInfo) -> list[str]:
        """Angekündigte IPv4-Adressen (ohne Link-Local); `host` zuerst, ohne Duplikate."""
        hosts: list[str] = []
        for addr in [discovery_info.host, *(str(a) for a in discovery_info.ip_addresses)]:
            if ":" in addr or addr.startswith("169.254.") or addr in hosts:
                continue
            hosts.append(addr)
        return hosts

    async def _first_reachable(self, hosts: list[str], port: int) -> str | None:
        for host in hosts:
            if await async_host_reachable(host, port):
                return host
        return None

    async def async_step_zeroconf(self, discovery_info: ZeroconfServiceInfo) -> ConfigFlowResult:
        hosts = self._candidate_hosts(discovery_info)
        port = discovery_info.port or DEFAULT_PORT
        companion_id = discovery_info.properties.get("id")

        # Bekannter Companion: Adresse nur ändern, wenn der aktuelle Host nicht mehr
        # erreichbar ist und eine angekündigte Adresse tatsächlich antwortet. Ein manuell
        # gesetzter, funktionierender Host wird nie still überschrieben.
        entry = (
            self.hass.config_entries.async_entry_for_domain_unique_id(DOMAIN, companion_id)
            if companion_id
            else next(
                (
                    e
                    for e in self._async_current_entries()
                    if e.data.get(CONF_PORT) == port and e.data.get(CONF_HOST) in hosts
                ),
                None,
            )
        )
        if entry is not None:
            current = (entry.data[CONF_HOST], entry.data[CONF_PORT])
            if (current[0] in hosts and current[1] == port) or await async_host_reachable(*current):
                return self.async_abort(reason="already_configured")
            if (host := await self._first_reachable(hosts, port)) is None:
                _LOGGER.debug("Zeroconf: keine angekündigte Adresse erreichbar (%s)", hosts)
                return self.async_abort(reason="cannot_connect")
            _LOGGER.info("Companion-Adresse aktualisiert: %s -> %s", current[0], host)
            self.hass.config_entries.async_update_entry(
                entry, data={**entry.data, CONF_HOST: host, CONF_PORT: port}
            )
            self.hass.config_entries.async_schedule_reload(entry.entry_id)
            return self.async_abort(reason="already_configured")

        if companion_id:
            await self.async_set_unique_id(companion_id)
        if (host := await self._first_reachable(hosts, port)) is None:
            return self.async_abort(reason="cannot_connect")
        self._host, self._port = host, port
        self.context["title_placeholders"] = {"host": self._host}
        return await self.async_step_zeroconf_confirm()

    async def async_step_zeroconf_confirm(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                info = await self._validate(self._host, self._port, user_input[CONF_TOKEN])
            except CannotConnect:
                errors["base"] = "cannot_connect"
            except InvalidAuth:
                errors["base"] = "invalid_auth"
            except Exception:  # noqa: BLE001
                _LOGGER.exception("Unerwarteter Fehler im Config-Flow")
                errors["base"] = "unknown"
            else:
                await self.async_set_unique_id(info["companion_id"])
                self._abort_if_unique_id_configured(
                    updates={CONF_HOST: self._host, CONF_PORT: self._port}
                )
                return self.async_create_entry(
                    title=self._host,
                    data={
                        CONF_HOST: self._host,
                        CONF_PORT: self._port,
                        CONF_TOKEN: user_input[CONF_TOKEN],
                    },
                )
        return self.async_show_form(
            step_id="zeroconf_confirm",
            data_schema=vol.Schema({vol.Required(CONF_TOKEN): _TOKEN}),
            description_placeholders={"host": self._host, "port": str(self._port)},
            errors=errors,
        )

    # --- Reauth / Neukonfiguration -----------------------------------------

    async def async_step_reauth(self, entry_data: Mapping[str, Any]) -> ConfigFlowResult:
        return await self.async_step_reauth_confirm()

    async def async_step_reauth_confirm(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        entry = self._get_reauth_entry()
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                info = await self._validate(
                    entry.data[CONF_HOST], entry.data[CONF_PORT], user_input[CONF_TOKEN]
                )
            except CannotConnect:
                errors["base"] = "cannot_connect"
            except InvalidAuth:
                errors["base"] = "invalid_auth"
            else:
                await self.async_set_unique_id(info["companion_id"])
                self._abort_if_unique_id_mismatch(reason="wrong_device")
                return self.async_update_reload_and_abort(
                    entry, data_updates={CONF_TOKEN: user_input[CONF_TOKEN]}
                )
        return self.async_show_form(
            step_id="reauth_confirm",
            data_schema=vol.Schema({vol.Required(CONF_TOKEN): _TOKEN}),
            description_placeholders={"host": entry.data[CONF_HOST]},
            errors=errors,
        )

    async def async_step_reconfigure(
        self, user_input: dict[str, Any] | None = None
    ) -> ConfigFlowResult:
        entry = self._get_reconfigure_entry()
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                info = await self._validate(
                    user_input[CONF_HOST], user_input[CONF_PORT], entry.data[CONF_TOKEN]
                )
            except CannotConnect:
                errors["base"] = "cannot_connect"
            except InvalidAuth:
                errors["base"] = "invalid_auth"
            else:
                await self.async_set_unique_id(info["companion_id"])
                self._abort_if_unique_id_mismatch(reason="wrong_device")
                return self.async_update_reload_and_abort(
                    entry,
                    data_updates={
                        CONF_HOST: user_input[CONF_HOST],
                        CONF_PORT: user_input[CONF_PORT],
                    },
                )
        return self.async_show_form(
            step_id="reconfigure",
            data_schema=vol.Schema(
                {
                    vol.Required(CONF_HOST, default=entry.data[CONF_HOST]): str,
                    vol.Required(CONF_PORT, default=entry.data[CONF_PORT]): vol.All(
                        vol.Coerce(int), vol.Range(1, 65535)
                    ),
                }
            ),
            errors=errors,
        )

    @staticmethod
    @callback
    def async_get_options_flow(config_entry: CineBridgeConfigEntry) -> OptionsFlow:
        return CineBridgeOptionsFlow()


class CineBridgeOptionsFlow(OptionsFlow):
    """Kategorien der standardmäßig aktivierten Shader-Parameter und madVR-Profilgruppe."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        if user_input is not None:
            return self.async_create_entry(data=user_input)

        entry: CineBridgeConfigEntry = self.config_entry
        coordinator = getattr(entry, "runtime_data", None)
        current_categories = entry.options.get(CONF_CATEGORIES, DEFAULT_CATEGORIES)
        categories = sorted(set(coordinator.categories if coordinator else []) | set(current_categories))
        groups = [
            g["path"]
            for g in (coordinator.section("madvr").get("profile_groups") or [] if coordinator else [])
        ]
        current_group = entry.options.get(CONF_MADVR_GROUP)
        if current_group and current_group not in groups:
            groups.append(current_group)

        schema: dict[Any, Any] = {
            vol.Required(CONF_CATEGORIES, default=current_categories): SelectSelector(
                SelectSelectorConfig(
                    options=categories,
                    multiple=True,
                    custom_value=True,
                    mode=SelectSelectorMode.DROPDOWN,
                )
            )
        }
        group_key = (
            vol.Optional(CONF_MADVR_GROUP, description={"suggested_value": current_group})
        )
        schema[group_key] = SelectSelector(
            SelectSelectorConfig(options=groups, custom_value=True, mode=SelectSelectorMode.DROPDOWN)
        )
        return self.async_show_form(step_id="init", data_schema=vol.Schema(schema))
