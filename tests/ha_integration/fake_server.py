"""Fake-Companion nach docs/PROTOCOL.md §3 für Tests der HA-Integration."""

from __future__ import annotations

import copy
import json
from typing import Any

from aiohttp import WSMsgType, web

CID = "11111111-2222-3333-4444-555555555555"
TOKEN = "geheim"
FX = "nnDYKOREL_reworked_no_logo.fx"


def sample_state() -> dict[str, Any]:
    def u(name, label, category, **kw):
        base = {
            "id": f"{FX}::{name}", "effect": FX, "name": name, "type": "int", "components": 1,
            "value": 0, "ui_type": "combo", "label": label, "category": category,
            "items": [], "min": None, "max": None, "step": None, "tooltip": "",
        }
        base.update(kw)
        return base

    return {
        "addon_connected": True,
        "player": {"running": True, "state": "playing", "file": "Film.mkv", "position": 12.5, "duration": 7200},
        "display": {"width": 3840, "height": 2160, "refresh_rate": 24.0, "hdr": False},
        "reshade": {
            "available": True, "version": "6.3.3.1921", "api_version": 14,
            "preset": "C:\\Program Files\\MPC-HC\\JVC NZ9.ini",
            "presets": ["C:\\Program Files\\MPC-HC\\JVC NZ9.ini", "C:\\Program Files\\MPC-HC\\Kino.ini"],
            "effects_enabled": True,
            "techniques": [{"id": f"{FX}::nnDYKOREL", "effect": FX, "name": "nnDYKOREL", "enabled": True}],
            "uniforms": [
                u("a6DF", "Rauschfilter", "EINFACHE KONFIGURATION", value=2,
                  items=["AUS", "gering", "mittel", "stark", "sehr stark"]),
                u("a6DE", "Monitoring-Ansicht", "DARSTELLUNG", type="bool", value=False, ui_type="checkbox"),
                u("b001", "Schärfe", "ERWEITERT", type="float", value=0.5, ui_type="slider", min=0.0, max=1.0, step=0.05),
                u("c001", "Farbe", "ERWEITERT", type="float", components=3, value=[1, 1, 1], ui_type="color"),
            ],
        },
        "madvr": {
            "available": True, "version": "0.92.17.0",
            "profile_groups": [
                {"path": "processing\\Profile Group 1", "profiles": ["Format Wechsel", "Zoom"],
                 "active": "Zoom", "autoselect": False}
            ],
            "info": {
                "original_video_size": [1920, 1080], "ar_adjusted_video_size": [1920, 1080],
                "video_crop_rect": [0, 140, 1919, 939], "frame_rate": 23.976, "refresh_rate": 60.0,
                "display_mode_size": [3840, 1606], "yuv_matrix": "TV.709",
                "hdr_output": False, "exclusive_mode_active": True,
            },
            "zoom": {"mode": None, "factor_x": 1.0, "factor_y": 1.0},
        },
    }


class FakeCompanion:
    def __init__(self) -> None:
        self.state = sample_state()
        self.token = TOKEN
        self.commands: list[dict[str, Any]] = []
        self.errors: dict[str, str] = {}  # cmd -> Fehlercode
        self.refuse = False  # Verbindungen sofort schließen
        self.silent_ping = False  # kein pong
        self.clients: list[web.WebSocketResponse] = []
        self.port = 0
        self._runner: web.AppRunner | None = None

    async def start(self, port: int = 0) -> None:
        app = web.Application()
        app.router.add_get("/ws", self._handler)
        self._runner = web.AppRunner(app)
        await self._runner.setup()
        site = web.TCPSite(self._runner, "127.0.0.1", port)
        await site.start()
        self.port = site._server.sockets[0].getsockname()[1]  # noqa: SLF001

    async def stop(self) -> None:
        await self.drop_clients()
        if self._runner:
            await self._runner.cleanup()
            self._runner = None

    async def drop_clients(self) -> None:
        for ws in list(self.clients):
            await ws.close()

    async def broadcast(self, msg: dict[str, Any]) -> None:
        for ws in list(self.clients):
            await ws.send_json(msg)

    async def push_state(self) -> None:
        await self.broadcast({"type": "state", "state": copy.deepcopy(self.state)})

    async def patch(self, *ops: tuple[str, Any]) -> None:
        await self.broadcast({"type": "patch", "ops": [{"path": p, "value": v} for p, v in ops]})

    async def _handler(self, request: web.Request) -> web.WebSocketResponse:
        ws = web.WebSocketResponse()
        await ws.prepare(request)
        if self.refuse:
            await ws.close()
            return ws
        first = await ws.receive()
        auth = json.loads(first.data)
        if auth.get("type") != "auth" or auth.get("token") != self.token:
            await ws.send_json({"type": "auth_failed"})
            await ws.close()
            return ws
        await ws.send_json({"type": "auth_ok", "companion_id": CID, "companion_version": "1.0.0", "protocol": 1})
        await ws.send_json({"type": "state", "state": copy.deepcopy(self.state)})
        self.clients.append(ws)
        try:
            async for msg in ws:
                if msg.type is not WSMsgType.TEXT:
                    continue
                data = json.loads(msg.data)
                if data["type"] == "ping":
                    if not self.silent_ping:
                        await ws.send_json({"type": "pong"})
                elif data["type"] == "cmd":
                    await self._command(ws, data)
        finally:
            if ws in self.clients:
                self.clients.remove(ws)
        return ws

    async def _command(self, ws: web.WebSocketResponse, data: dict[str, Any]) -> None:
        self.commands.append(data)
        cmd, req = data["cmd"], data["req"]
        if cmd in self.errors:
            await ws.send_json({"type": "result", "req": req, "ok": False, "error": self.errors[cmd]})
            return
        reshade, madvr = self.state["reshade"], self.state["madvr"]
        value: Any = None
        patches: list[tuple[str, Any]] = []
        if cmd == "reshade.set_uniform":
            uniform = next((x for x in reshade["uniforms"] if x["id"] == data["id"]), None)
            if uniform is None:
                await ws.send_json({"type": "result", "req": req, "ok": False, "error": "unknown_id"})
                return
            uniform["value"] = value = data["value"]
            patches.append((f"reshade.uniform:{data['id']}", value))
        elif cmd == "reshade.set_technique":
            tech = next(x for x in reshade["techniques"] if x["id"] == data["id"])
            tech["enabled"] = data["enabled"]
            patches.append((f"reshade.technique:{data['id']}", data["enabled"]))
        elif cmd == "reshade.set_effects":
            reshade["effects_enabled"] = data["enabled"]
            patches.append(("reshade.effects_enabled", data["enabled"]))
        elif cmd == "reshade.set_preset":
            reshade["preset"] = data["preset"]
            patches.append(("reshade", copy.deepcopy(reshade)))
        elif cmd == "madvr.activate_profile":
            group = madvr["profile_groups"][0]
            group.update(active=data["profile"], autoselect=False)
            patches.append((f"madvr.profile:{group['path']}", {"active": data["profile"], "autoselect": False}))
        elif cmd == "madvr.autoselect_profile":
            group = madvr["profile_groups"][0]
            group["autoselect"] = True
            patches.append((f"madvr.profile:{group['path']}", {"active": group["active"], "autoselect": True}))
        elif cmd == "madvr.set_zoom":
            madvr["zoom"].update({k: v for k, v in data.items() if k.startswith("factor_")})
            patches.append(("madvr.zoom", copy.deepcopy(madvr["zoom"])))
        await ws.send_json({"type": "result", "req": req, "ok": True, "value": value})
        if patches:
            await self.patch(*patches)
