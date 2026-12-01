"""Schalter: Effekte gesamt, bool-Shader-Parameter, Techniken."""

from __future__ import annotations

from typing import Any

from homeassistant.components.switch import SwitchEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity import EntityCategory
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import CineBridgeReshadeEntity, CineBridgeUniformEntity, setup_dynamic


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    def build(coordinator: CineBridgeCoordinator):
        yield EffectsSwitch(coordinator)
        for uniform in coordinator.uniforms:
            if uniform.get("type") == "bool" and uniform.get("components", 1) == 1:
                yield UniformSwitch(coordinator, uniform)
        for tech in coordinator.techniques:
            yield TechniqueSwitch(coordinator, tech)

    setup_dynamic(entry, async_add_entities, build)


class EffectsSwitch(CineBridgeReshadeEntity, SwitchEntity):
    _attr_translation_key = "effects_enabled"

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "reshade_effects")

    @property
    def is_on(self) -> bool | None:
        value = self.coordinator.section("reshade").get("effects_enabled")
        return None if value is None else bool(value)

    async def async_turn_on(self, **kwargs: Any) -> None:
        await self._command("reshade.set_effects", enabled=True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        await self._command("reshade.set_effects", enabled=False)


class UniformSwitch(CineBridgeUniformEntity, SwitchEntity):
    @property
    def is_on(self) -> bool | None:
        uniform = self.uniform
        return None if not uniform else bool(uniform.get("value"))

    async def async_turn_on(self, **kwargs: Any) -> None:
        await self._set_value(True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        await self._set_value(False)


class TechniqueSwitch(CineBridgeReshadeEntity, SwitchEntity):
    """Technik an/aus; standardmäßig deaktiviert."""

    _attr_entity_registry_enabled_default = False
    _attr_entity_category = EntityCategory.CONFIG

    def __init__(self, coordinator: CineBridgeCoordinator, tech: dict[str, Any]) -> None:
        self.tech_id: str = tech["id"]
        super().__init__(coordinator, f"reshade_technique_{tech['effect']}_{tech['name']}")
        self._attr_name = f"Technik {tech['name']}"

    @property
    def _tech(self) -> dict[str, Any] | None:
        return self.coordinator.technique(self.tech_id)

    @property
    def available(self) -> bool:
        return super().available and self._tech is not None

    @property
    def is_on(self) -> bool | None:
        tech = self._tech
        return None if not tech else bool(tech.get("enabled"))

    async def _set(self, enabled: bool) -> None:
        await self._command("reshade.set_technique", id=self.tech_id, enabled=enabled)

    async def async_turn_on(self, **kwargs: Any) -> None:
        await self._set(True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        await self._set(False)
