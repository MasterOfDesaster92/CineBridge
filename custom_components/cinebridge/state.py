"""Zustandsmodell: Patches aus PROTOCOL.md §3 anwenden und Hilfsabfragen."""

from __future__ import annotations

import re
from typing import Any

# Frühe Schreibweise aus dem Protokoll-Entwurf, wird zusätzlich akzeptiert.
_BRACKET = re.compile(r"^reshade\.uniforms\[id=(?P<id>.+)\]\.value$")

_TOP_LEVEL = {"addon_connected", "player", "display", "reshade", "madvr"}
_NESTED = {
    "reshade.preset",
    "reshade.effects_enabled",
    "madvr.available",
    "madvr.info",
    "madvr.zoom",
}


def _find(items: list[dict[str, Any]] | None, key: str, value: str) -> dict[str, Any] | None:
    for item in items or []:
        if item.get(key) == value:
            return item
    return None


def apply_patch(state: dict[str, Any], op: dict[str, Any]) -> bool:
    """Wendet eine Patch-Operation an. `True`, wenn der Pfad bekannt war und etwas geändert wurde."""
    path = op.get("path")
    if not isinstance(path, str) or "value" not in op:
        return False
    value = op["value"]

    if path in _TOP_LEVEL:
        state[path] = value
        return True
    if path in _NESTED:
        section, key = path.split(".", 1)
        state.setdefault(section, {})[key] = value
        return True

    if match := _BRACKET.match(path):
        kind, ident, field = "reshade.uniform", match["id"], "value"
    else:
        kind, sep, ident = path.partition(":")
        field = ""
        if not sep:
            return False

    if kind == "reshade.uniform":
        uniform = _find(state.get("reshade", {}).get("uniforms"), "id", ident)
        if uniform is None:
            return False
        uniform["value"] = value
        return True
    if kind == "reshade.technique":
        tech = _find(state.get("reshade", {}).get("techniques"), "id", ident)
        if tech is None:
            return False
        tech["enabled"] = value
        return True
    if kind == "madvr.profile":
        group = _find(state.get("madvr", {}).get("profile_groups"), "path", ident)
        if group is None or not isinstance(value, dict):
            return False
        group.update(value)
        return True
    return False


def preset_name(path: str) -> str:
    """Anzeigename eines Presets: Dateiname ohne `.ini` (Windows- und POSIX-Pfade)."""
    name = re.split(r"[\\/]", path)[-1]
    return name[:-4] if name.lower().endswith(".ini") else name


def rect_size(rect: list[int] | None) -> tuple[int, int] | None:
    """Breite/Höhe eines Rechtecks `[links, oben, rechts, unten]` (Grenzen inklusiv)."""
    if not rect or len(rect) != 4:
        return None
    left, top, right, bottom = rect
    return right - left + 1, bottom - top + 1
