"""Gemeinsame Basisklassen und Hilfen für CineBridge-Entitäten."""

from __future__ import annotations

from collections.abc import Callable, Iterable
from typing import Any

from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity import Entity
from homeassistant.helpers.entity_platform import AddEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from .const import CONF_CATEGORIES, DEFAULT_CATEGORIES, DOMAIN, SECTION_MADVR, SECTION_RESHADE
from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .services import async_run_command

DEVICE_NAMES = {SECTION_MADVR: "madVR", SECTION_RESHADE: "ReShade"}


def device_info(coordinator: CineBridgeCoordinator, section: str | None) -> DeviceInfo:
    """Drei Geräte: CineBridge (Companion), madVR und ReShade (über das Companion-Gerät)."""
    cid = coordinator.companion_id
    if section is None:
        info = coordinator.client.auth_info if coordinator.client else {}
        return DeviceInfo(
            identifiers={(DOMAIN, cid)},
            name=f"CineBridge {coordinator.config_entry.title}",
            manufacturer="CineBridge",
            model="Companion",
            sw_version=info.get("companion_version"),
        )
    info = DeviceInfo(
        identifiers={(DOMAIN, f"{cid}_{section}")},
        name=DEVICE_NAMES[section],
        manufacturer="CineBridge",
        model=DEVICE_NAMES[section],
        sw_version=coordinator.section(section).get("version"),
    )
    # Neuere HA-Versionen ersetzen `via_device` (Tupel) durch `via_device_id`;
    # ältere kennen nur `via_device`.
    if "via_device_id" in DeviceInfo.__annotations__:
        parent = dr.async_get(coordinator.hass).async_get_device(identifiers={(DOMAIN, cid)})
        if parent is not None:
            info["via_device_id"] = parent.id  # type: ignore[typeddict-unknown-key]
            return info
    info["via_device"] = (DOMAIN, cid)
    return info


class CineBridgeEntity(CoordinatorEntity[CineBridgeCoordinator]):
    """Basis: verfügbar nur bei bestehender Verbindung (und, je Gerät, verfügbarem madVR/ReShade)."""

    _attr_has_entity_name = True
    _section: str | None = None  # None = Companion-Gerät

    def __init__(self, coordinator: CineBridgeCoordinator, key: str) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{coordinator.companion_id}_{key}"
        self._attr_device_info = device_info(coordinator, self._section)

    @property
    def available(self) -> bool:
        if not self.coordinator.connected:
            return False
        if self._section is None:
            return True
        return bool(self.coordinator.section(self._section).get("available"))

    async def _command(self, cmd: str, **params: Any) -> Any:
        return await async_run_command(self.coordinator, cmd, **params)


class CineBridgeMadvrEntity(CineBridgeEntity):
    _section = SECTION_MADVR


class CineBridgeReshadeEntity(CineBridgeEntity):
    _section = SECTION_RESHADE


class CineBridgeUniformEntity(CineBridgeReshadeEntity):
    """Entität zu einem ReShade-Uniform; verschwindet das Uniform (Reload), wird sie unavailable."""

    def __init__(self, coordinator: CineBridgeCoordinator, uniform: dict[str, Any]) -> None:
        self.uniform_id: str = uniform["id"]
        super().__init__(coordinator, f"reshade_{uniform['effect']}_{uniform['name']}")
        self._attr_name = (uniform.get("label") or uniform["name"]).strip()
        category = uniform.get("category") or ""
        self._attr_entity_registry_enabled_default = category in enabled_categories(
            coordinator.config_entry
        )

    @property
    def uniform(self) -> dict[str, Any] | None:
        return self.coordinator.uniform(self.uniform_id)

    @property
    def available(self) -> bool:
        return super().available and self.uniform is not None

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        uniform = self.uniform
        if not uniform:
            return None
        attrs = {"effect": uniform.get("effect"), "uniform": uniform.get("name")}
        if uniform.get("category"):
            attrs["category"] = uniform["category"]
        if uniform.get("tooltip"):
            attrs["tooltip"] = uniform["tooltip"]
        return attrs

    async def _set_value(self, value: Any) -> None:
        read_back = await self._command("reshade.set_uniform", id=self.uniform_id, value=value)
        if read_back is not None:
            self.coordinator.apply_local(f"reshade.uniform:{self.uniform_id}", read_back)


def enabled_categories(entry: CineBridgeConfigEntry) -> list[str]:
    return entry.options.get(CONF_CATEGORIES, DEFAULT_CATEGORIES)


def setup_dynamic(
    entry: CineBridgeConfigEntry,
    async_add_entities: AddEntitiesCallback,
    build: Callable[[CineBridgeCoordinator], Iterable[Entity]],
) -> None:
    """Fügt Entitäten hinzu und ergänzt später neu auftauchende (z. B. nach Shader-Reload)."""
    coordinator = entry.runtime_data
    known: set[str] = set()

    @callback
    def _add() -> None:
        new = []
        for entity in build(coordinator):
            if entity.unique_id not in known:
                known.add(entity.unique_id)
                new.append(entity)
        if new:
            async_add_entities(new)

    entry.async_on_unload(coordinator.async_add_listener(_add))
    _add()
