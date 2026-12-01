"""Button: Preset speichern."""

from __future__ import annotations

from homeassistant.components.button import ButtonEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import CineBridgeReshadeEntity


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    async_add_entities([SavePresetButton(entry.runtime_data)])


class SavePresetButton(CineBridgeReshadeEntity, ButtonEntity):
    _attr_translation_key = "save_preset"

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "reshade_save_preset")

    async def async_press(self) -> None:
        await self._command("reshade.save_preset")
