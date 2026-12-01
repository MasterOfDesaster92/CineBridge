"""Select-Entitäten: madVR-Bildformat, ReShade-Preset, Shader-Kombinationsfelder."""

from __future__ import annotations

from typing import Any

from homeassistant.components.select import SelectEntity
from homeassistant.core import HomeAssistant
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from .const import AUTO_OPTION, CONF_MADVR_GROUP
from .coordinator import CineBridgeConfigEntry, CineBridgeCoordinator
from .entity import (
    CineBridgeMadvrEntity,
    CineBridgeReshadeEntity,
    CineBridgeUniformEntity,
    setup_dynamic,
)
from .state import preset_name


def is_combo(uniform: dict[str, Any]) -> bool:
    return (
        uniform.get("components", 1) == 1
        and uniform.get("ui_type") == "combo"
        and uniform.get("type") in ("int", "uint")
        and bool(uniform.get("items"))
    )


async def async_setup_entry(
    hass: HomeAssistant, entry: CineBridgeConfigEntry, async_add_entities: AddEntitiesCallback
) -> None:
    def build(coordinator: CineBridgeCoordinator):
        yield MadvrFormatSelect(coordinator)
        yield ReshadePresetSelect(coordinator)
        for uniform in coordinator.uniforms:
            if is_combo(uniform):
                yield UniformSelect(coordinator, uniform)

    setup_dynamic(entry, async_add_entities, build)


class MadvrFormatSelect(CineBridgeMadvrEntity, SelectEntity):
    """Bildformat = madVR-Profil der konfigurierten Gruppe (Zoom Control) plus „Automatisch“."""

    _attr_translation_key = "madvr_format"

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "madvr_format")

    @property
    def _group(self) -> dict[str, Any] | None:
        groups = self.coordinator.section("madvr").get("profile_groups") or []
        wanted = self.coordinator.config_entry.options.get(CONF_MADVR_GROUP)
        if wanted:
            return next((g for g in groups if g.get("path") == wanted), None)
        return groups[0] if groups else None

    @property
    def available(self) -> bool:
        return super().available and self._group is not None

    @property
    def options(self) -> list[str]:
        group = self._group
        return [*(group.get("profiles") or []), AUTO_OPTION] if group else []

    @property
    def current_option(self) -> str | None:
        group = self._group
        if not group:
            return None
        if group.get("autoselect"):
            return AUTO_OPTION
        active = group.get("active")
        return active if active in (group.get("profiles") or []) else None

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        group = self._group
        return {"group": group.get("path"), "active_profile": group.get("active")} if group else None

    async def async_select_option(self, option: str) -> None:
        group = self._group
        if group is None:
            return
        if option == AUTO_OPTION:
            await self._command("madvr.autoselect_profile", group=group["path"])
        else:
            await self._command("madvr.activate_profile", group=group["path"], profile=option)


class ReshadePresetSelect(CineBridgeReshadeEntity, SelectEntity):
    _attr_translation_key = "reshade_preset"

    def __init__(self, coordinator: CineBridgeCoordinator) -> None:
        super().__init__(coordinator, "reshade_preset")

    @property
    def _paths(self) -> dict[str, str]:
        """Anzeigename → Pfad (aktuelles Preset immer enthalten)."""
        reshade = self.coordinator.section("reshade")
        paths = list(reshade.get("presets") or [])
        if (current := reshade.get("preset")) and current not in paths:
            paths.append(current)
        return {preset_name(p): p for p in paths}

    @property
    def options(self) -> list[str]:
        return list(self._paths)

    @property
    def current_option(self) -> str | None:
        current = self.coordinator.section("reshade").get("preset")
        return preset_name(current) if current else None

    @property
    def extra_state_attributes(self) -> dict[str, Any] | None:
        return {"path": self.coordinator.section("reshade").get("preset")}

    async def async_select_option(self, option: str) -> None:
        path = self._paths.get(option, option)
        await self._command("reshade.set_preset", preset=path)


class UniformSelect(CineBridgeUniformEntity, SelectEntity):
    def __init__(self, coordinator: CineBridgeCoordinator, uniform: dict[str, Any]) -> None:
        super().__init__(coordinator, uniform)
        self._items: list[str] = list(uniform.get("items") or [])

    @property
    def options(self) -> list[str]:
        uniform = self.uniform
        return list(uniform["items"]) if uniform else self._items

    @property
    def current_option(self) -> str | None:
        uniform = self.uniform
        if not uniform:
            return None
        try:
            return uniform["items"][int(uniform["value"])]
        except (IndexError, ValueError, TypeError, KeyError):
            return None

    async def async_select_option(self, option: str) -> None:
        await self._set_value(self.options.index(option))
