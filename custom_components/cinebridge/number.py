"""Zahlen: madVR-Zoomfaktoren (standardmäßig aus) und numerische Shader-Parameter."""

from __future__ import annotations

from typing import Any

from homeassistant.components.number import NumberEntity, NumberMode
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import CineBridgeMadvrEntity, CineBridgeUniformEntity, setup_dynamic
from .select import is_combo

_UNBOUNDED = 1_000_000.0


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    def build(coordinator: CineBridgeCoordinator):
        yield ZoomNumber(coordinator, "x")
        yield ZoomNumber(coordinator, "y")
        for uniform in coordinator.uniforms:
            if (
                uniform.get("components", 1) == 1
                and uniform.get("type") in ("int", "uint", "float")
                and not is_combo(uniform)
            ):
                yield UniformNumber(coordinator, uniform)

    setup_dynamic(entry, async_add_entities, build)


class ZoomNumber(CineBridgeMadvrEntity, NumberEntity):
    _attr_entity_registry_enabled_default = False
    _attr_native_min_value = 0.1
    _attr_native_max_value = 5.0
    _attr_native_step = 0.01
    _attr_mode = NumberMode.BOX

    def __init__(self, coordinator: CineBridgeCoordinator, axis: str) -> None:
        super().__init__(coordinator, f"madvr_zoom_{axis}")
        self._axis = axis
        self._attr_translation_key = f"zoom_{axis}"

    @property
    def native_value(self) -> float | None:
        return (self.coordinator.section("madvr").get("zoom") or {}).get(f"factor_{self._axis}")

    async def async_set_native_value(self, value: float) -> None:
        await self._command("madvr.set_zoom", **{f"factor_{self._axis}": value})


class UniformNumber(CineBridgeUniformEntity, NumberEntity):
    def __init__(self, coordinator: CineBridgeCoordinator, uniform: dict[str, Any]) -> None:
        super().__init__(coordinator, uniform)
        is_int = uniform.get("type") in ("int", "uint")
        low = uniform.get("min")
        high = uniform.get("max")
        if low is None:
            low = 0 if uniform.get("type") == "uint" else -_UNBOUNDED
        self._attr_native_min_value = float(low)
        self._attr_native_max_value = float(high if high is not None else _UNBOUNDED)
        step = uniform.get("step")
        self._attr_native_step = float(step) if step else (1.0 if is_int else 0.01)
        bounded = uniform.get("min") is not None and uniform.get("max") is not None
        self._attr_mode = (
            NumberMode.SLIDER if bounded and uniform.get("ui_type") == "slider" else NumberMode.BOX
        )
        self._is_int = is_int

    @property
    def native_value(self) -> float | None:
        uniform = self.uniform
        return None if not uniform else uniform.get("value")

    async def async_set_native_value(self, value: float) -> None:
        await self._set_value(int(round(value)) if self._is_int else value)
