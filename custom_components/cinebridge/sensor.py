"""Sensoren: madVR-Info (Strg+J), Player, Companion."""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass
from typing import Any

from homeassistant.components.sensor import (
    SensorDeviceClass,
    SensorEntity,
    SensorEntityDescription,
)
from homeassistant.const import UnitOfFrequency
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity import EntityCategory
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import CineBridgeEntity, CineBridgeMadvrEntity
from .state import rect_size


def _size(value: list[int] | None) -> str | None:
    return f"{value[0]}x{value[1]}" if value and len(value) == 2 else None


def _crop(value: list[int] | None) -> str | None:
    size = rect_size(value)
    return f"{size[0]}x{size[1]}" if size else None


@dataclass(frozen=True, kw_only=True)
class MadvrSensorDescription(SensorEntityDescription):
    field: str
    convert: Callable[[Any], Any] = lambda v: v


MADVR_SENSORS: tuple[MadvrSensorDescription, ...] = (
    MadvrSensorDescription(
        key="original_video_size", translation_key="original_video_size",
        field="original_video_size", convert=_size,
    ),
    MadvrSensorDescription(
        key="ar_adjusted_video_size", translation_key="ar_adjusted_video_size",
        field="ar_adjusted_video_size", convert=_size,
    ),
    MadvrSensorDescription(
        key="video_crop_rect", translation_key="video_crop_rect",
        field="video_crop_rect", convert=_crop,
    ),
    MadvrSensorDescription(
        key="frame_rate", translation_key="frame_rate", field="frame_rate",
        native_unit_of_measurement="fps", suggested_display_precision=3,
    ),
    MadvrSensorDescription(
        key="refresh_rate", translation_key="refresh_rate", field="refresh_rate",
        device_class=SensorDeviceClass.FREQUENCY,
        native_unit_of_measurement=UnitOfFrequency.HERTZ, suggested_display_precision=2,
    ),
    MadvrSensorDescription(
        key="display_mode", translation_key="display_mode",
        field="display_mode_size", convert=_size,
    ),
    MadvrSensorDescription(key="yuv_matrix", translation_key="yuv_matrix", field="yuv_matrix"),
)


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    c = entry.runtime_data
    async_add_entities(
        [
            *(MadvrSensor(c, d) for d in MADVR_SENSORS),
            CompanionVersionSensor(c),
            PlayerStateSensor(c),
            PlayerFileSensor(c),
        ]
    )


class MadvrSensor(CineBridgeMadvrEntity, SensorEntity):
    entity_description: MadvrSensorDescription

    def __init__(self, coordinator: CineBridgeCoordinator, description: MadvrSensorDescription) -> None:
        super().__init__(coordinator, f"madvr_{description.key}")
        self.entity_description = description

    @property
    def _info(self) -> dict[str, Any]:
        return self.coordinator.section("madvr").get("info") or {}

    @property
    def native_value(self) -> Any:
        value = self._info.get(self.entity_description.field)
        return None if value is None else self.entity_description.convert(value)

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        value = self._info.get(self.entity_description.field)
        if isinstance(value, list) and len(value) == 4:  # Rechteck
            return {"rect": value}
        return None


class CompanionVersionSensor(CineBridgeEntity, SensorEntity):
    _attr_translation_key = "companion_version"
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "companion_version")

    @property
    def native_value(self) -> str | None:
        return self.coordinator.client.auth_info.get("companion_version") if self.coordinator.client else None

    @property
    def extra_state_attributes(self) -> dict[str, Any]:
        return {
            "madvr_version": self.coordinator.section("madvr").get("version"),
            "reshade_version": self.coordinator.section("reshade").get("version"),
            "reshade_api_version": self.coordinator.section("reshade").get("api_version"),
        }


class PlayerStateSensor(CineBridgeEntity, SensorEntity):
    _attr_translation_key = "player_state"
    _attr_device_class = SensorDeviceClass.ENUM
    _attr_options = ["playing", "paused", "stopped"]

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "player_state")

    @property
    def native_value(self) -> str | None:
        player = self.coordinator.data.get("player") or {}
        if not player.get("running"):
            return "stopped"
        state = player.get("state")
        return state if state in self._attr_options else None

    @property
    def extra_state_attributes(self) -> dict[str, Any]:
        player = self.coordinator.data.get("player") or {}
        return {k: player.get(k) for k in ("running", "position", "duration")}


class PlayerFileSensor(CineBridgeEntity, SensorEntity):
    _attr_translation_key = "player_file"

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "player_file")

    @property
    def native_value(self) -> str | None:
        return (self.coordinator.data.get("player") or {}).get("file") or None
