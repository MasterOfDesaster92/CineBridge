"""Binärsensoren: Verbindung, Add-on, HDR-Ausgabe, Exklusivmodus."""

from __future__ import annotations

from homeassistant.components.binary_sensor import (
    BinarySensorDeviceClass,
    BinarySensorEntity,
)
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity import EntityCategory
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import CineBridgeEntity, CineBridgeMadvrEntity


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    c = entry.runtime_data
    async_add_entities(
        [
            ConnectedSensor(c),
            AddonConnectedSensor(c),
            MadvrInfoFlag(c, "hdr_output", "hdr_output"),
            MadvrInfoFlag(c, "exclusive_mode_active", "exclusive_mode"),
        ]
    )


class ConnectedSensor(CineBridgeEntity, BinarySensorEntity):
    """Verbindung HA ⇄ Companion; bleibt auch bei Verbindungsverlust verfügbar."""

    _attr_translation_key = "connected"
    _attr_device_class = BinarySensorDeviceClass.CONNECTIVITY
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "connected")

    @property
    def available(self) -> bool:
        return True

    @property
    def is_on(self) -> bool:
        return self.coordinator.connected


class AddonConnectedSensor(CineBridgeEntity, BinarySensorEntity):
    _attr_translation_key = "addon_connected"
    _attr_device_class = BinarySensorDeviceClass.CONNECTIVITY
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "addon_connected")

    @property
    def is_on(self) -> bool:
        return bool(self.coordinator.data.get("addon_connected"))


class MadvrInfoFlag(CineBridgeMadvrEntity, BinarySensorEntity):
    def __init__(self, coordinator: CineBridgeCoordinator, field: str, key: str) -> None:
        super().__init__(coordinator, f"madvr_{key}")
        self._field = field
        self._attr_translation_key = key

    @property
    def is_on(self) -> bool | None:
        value = (self.coordinator.section("madvr").get("info") or {}).get(self._field)
        return None if value is None else bool(value)
