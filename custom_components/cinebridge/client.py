"""WebSocket-Client für den CineBridge-Companion (PROTOCOL.md §3)."""

from __future__ import annotations

import asyncio
from collections.abc import Callable
import contextlib
import json
import logging
from typing import Any

import aiohttp

from . import const
from .const import PROTOCOL_VERSION

_LOGGER = logging.getLogger(__name__)


class CineBridgeError(Exception):
    """Basisklasse für Fehler der Integration."""


class CannotConnect(CineBridgeError):
    """Der Companion ist nicht erreichbar."""


class InvalidAuth(CineBridgeError):
    """Das Token wurde abgelehnt."""


class CommandError(CineBridgeError):
    """Ein Befehl wurde vom Companion/Add-on abgelehnt."""

    def __init__(self, error: str) -> None:
        super().__init__(error)
        self.error = error


def ws_url(host: str, port: int) -> str:
    """WebSocket-URL des Companions."""
    if ":" in host and not host.startswith("["):
        host = f"[{host}]"  # IPv6
    return f"ws://{host}:{port}/ws"


async def _authenticate(ws: aiohttp.ClientWebSocketResponse, token: str) -> dict[str, Any]:
    """Auth-Handshake; liefert die `auth_ok`-Nachricht."""
    await ws.send_json(
        {"type": "auth", "token": token, "client": "home-assistant", "protocol": PROTOCOL_VERSION}
    )
    try:
        msg = await ws.receive(timeout=const.CONNECT_TIMEOUT)
    except TimeoutError as err:
        raise CannotConnect("Zeitüberschreitung bei der Anmeldung") from err
    if msg.type is not aiohttp.WSMsgType.TEXT:
        raise CannotConnect("Verbindung während der Anmeldung geschlossen")
    try:
        data = json.loads(msg.data)
    except ValueError as err:
        raise CannotConnect("Ungültige Antwort bei der Anmeldung") from err
    if data.get("type") == "auth_failed":
        raise InvalidAuth
    if data.get("type") != "auth_ok":
        raise CannotConnect("Unerwartete Antwort bei der Anmeldung")
    return data


async def async_validate(
    session: aiohttp.ClientSession, host: str, port: int, token: str
) -> dict[str, Any]:
    """Prüft Erreichbarkeit und Token; liefert `auth_ok` (mit `companion_id`)."""
    try:
        async with asyncio.timeout(const.CONNECT_TIMEOUT):
            ws = await session.ws_connect(ws_url(host, port))
        try:
            return await _authenticate(ws, token)
        finally:
            await ws.close()
    except (aiohttp.ClientError, OSError, TimeoutError) as err:
        raise CannotConnect(str(err)) from err


async def async_host_reachable(host: str, port: int, timeout: float = 3.0) -> bool:
    """Prüft per TCP-Verbindungsaufbau, ob `host:port` erreichbar ist."""
    try:
        async with asyncio.timeout(timeout):
            _reader, writer = await asyncio.open_connection(host, port)
    except (OSError, TimeoutError):
        return False
    writer.close()
    with contextlib.suppress(OSError):
        await writer.wait_closed()
    return True


class CineBridgeClient:
    """Hält die WebSocket-Verbindung (mit Backoff) und führt Befehle aus."""

    def __init__(
        self,
        session: aiohttp.ClientSession,
        host: str,
        port: int,
        token: str,
        *,
        on_message: Callable[[dict[str, Any]], None],
        on_disconnect: Callable[[], None],
        on_auth_failed: Callable[[], None],
    ) -> None:
        self._session = session
        self.host = host
        self.port = port
        self._token = token
        self._on_message = on_message
        self._on_disconnect = on_disconnect
        self._on_auth_failed = on_auth_failed
        self._task: asyncio.Task[None] | None = None
        self._ws: aiohttp.ClientWebSocketResponse | None = None
        self._pending: dict[int, asyncio.Future[dict[str, Any]]] = {}
        self._next_id = 1
        self._alive = asyncio.Event()
        self._first_state: asyncio.Future[None] | None = None
        self.auth_info: dict[str, Any] = {}

    @property
    def connected(self) -> bool:
        return self._ws is not None and not self._ws.closed

    def start(self) -> asyncio.Future[None]:
        """Startet die Verbindungsschleife. Das Future endet mit dem ersten `state`."""
        loop = asyncio.get_running_loop()
        self._first_state = loop.create_future()
        self._task = loop.create_task(self._run(), name=f"cinebridge-ws-{self.host}")
        return self._first_state

    def signal_first_state(self) -> None:
        if self._first_state and not self._first_state.done():
            self._first_state.set_result(None)

    def _fail_first(self, err: Exception) -> None:
        if self._first_state and not self._first_state.done():
            self._first_state.set_exception(err)

    async def stop(self) -> None:
        """Beendet Schleife und Verbindung."""
        task, self._task = self._task, None
        if task:
            task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await task
        if self._first_state and not self._first_state.done():
            self._first_state.cancel()

    async def _run(self) -> None:
        backoff = const.BACKOFF_MIN
        while True:
            try:
                await self._session_once()
                backoff = const.BACKOFF_MIN  # war verbunden
            except InvalidAuth:
                _LOGGER.warning("CineBridge %s: Token abgelehnt", self.host)
                self._fail_first(InvalidAuth())
                self._on_auth_failed()
                return
            except (CineBridgeError, aiohttp.ClientError, OSError, TimeoutError) as err:
                _LOGGER.debug("CineBridge %s: Verbindung fehlgeschlagen: %s", self.host, err)
                self._fail_first(CannotConnect(str(err)))
            except asyncio.CancelledError:
                raise
            except Exception:
                _LOGGER.exception("CineBridge %s: unerwarteter Fehler in der Verbindung", self.host)
                self._fail_first(CannotConnect("unerwarteter Fehler"))
            self._on_disconnect()
            await asyncio.sleep(backoff)
            backoff = min(backoff * 2, const.BACKOFF_MAX)

    async def _session_once(self) -> None:
        async with asyncio.timeout(const.CONNECT_TIMEOUT):
            ws = await self._session.ws_connect(ws_url(self.host, self.port))
        ping_task: asyncio.Task[None] | None = None
        try:
            self.auth_info = await _authenticate(ws, self._token)
            self._ws = ws
            self._alive.set()
            ping_task = asyncio.get_running_loop().create_task(self._ping_loop(ws))
            _LOGGER.debug("CineBridge %s: verbunden", self.host)
            async for msg in ws:
                if msg.type is not aiohttp.WSMsgType.TEXT:
                    continue
                self._alive.set()
                try:
                    data = json.loads(msg.data)
                except ValueError:
                    _LOGGER.debug("Ungültige JSON-Nachricht ignoriert")
                    continue
                if isinstance(data, dict):
                    self._dispatch(data)
        finally:
            self._ws = None
            if ping_task:
                ping_task.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await ping_task
            for fut in self._pending.values():
                if not fut.done():
                    fut.set_exception(CommandError("not_connected"))
            self._pending.clear()
            await ws.close()

    def _dispatch(self, data: dict[str, Any]) -> None:
        mtype = data.get("type")
        if mtype == "result":
            fut = self._pending.pop(data.get("req"), None)
            if fut and not fut.done():
                fut.set_result(data)
        elif mtype == "pong":
            return
        else:
            self._on_message(data)

    async def _ping_loop(self, ws: aiohttp.ClientWebSocketResponse) -> None:
        """Alle `PING_INTERVAL` s ein `ping`; ohne Lebenszeichen in `PONG_TIMEOUT` s: Verbindung tot."""
        while True:
            await asyncio.sleep(const.PING_INTERVAL)
            self._alive.clear()
            await ws.send_json({"type": "ping"})
            try:
                async with asyncio.timeout(const.PONG_TIMEOUT):
                    await self._alive.wait()
            except TimeoutError:
                _LOGGER.warning("CineBridge %s: kein pong, Verbindung wird getrennt", self.host)
                await ws.close()
                return

    async def send_command(
        self, cmd: str, timeout: float | None = None, **params: Any
    ) -> Any:
        """Sendet einen Befehl und wartet auf `result`. Liefert `value` (ggf. None)."""
        ws = self._ws
        if ws is None or ws.closed:
            raise CommandError("not_connected")
        cmd_id = self._next_id
        self._next_id += 1
        fut: asyncio.Future[dict[str, Any]] = asyncio.get_running_loop().create_future()
        self._pending[cmd_id] = fut
        try:
            # `req` = Nachrichtennummer; `id` bleibt für Uniform-/Technik-IDs frei (PROTOCOL.md §3).
            await ws.send_json({"type": "cmd", **params, "req": cmd_id, "cmd": cmd})
            async with asyncio.timeout(timeout or const.COMMAND_TIMEOUT):
                result = await fut
        except TimeoutError as err:
            raise CommandError("timeout") from err
        except (aiohttp.ClientError, ConnectionError) as err:
            raise CommandError("not_connected") from err
        finally:
            self._pending.pop(cmd_id, None)
        if not result.get("ok"):
            raise CommandError(str(result.get("error", "failed")))
        return result.get("value")
