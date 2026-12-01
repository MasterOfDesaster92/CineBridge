"""Fixtures: Fake-Companion und Config-Eintrag."""

from __future__ import annotations

from collections.abc import AsyncGenerator
from pathlib import Path
import sys
from unittest.mock import patch

import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from fake_server import CID, TOKEN, FakeCompanion  # noqa: E402

from custom_components.cinebridge import const  # noqa: E402
from custom_components.cinebridge.const import DOMAIN  # noqa: E402

pytest_plugins = "pytest_homeassistant_custom_component"


@pytest.fixture(autouse=True)
def _auto_enable(enable_custom_integrations, socket_enabled):
    """Eigene Integration laden; lokale Sockets für den Fake-Server erlauben."""


@pytest.fixture(autouse=True)
def _fast_timings():
    with (
        patch.object(const, "BACKOFF_MIN", 0.05),
        patch.object(const, "BACKOFF_MAX", 0.2),
        patch.object(const, "PING_INTERVAL", 0.3),
        patch.object(const, "PONG_TIMEOUT", 0.3),
        patch.object(const, "CONNECT_TIMEOUT", 2),
        patch.object(const, "FIRST_STATE_TIMEOUT", 3),
    ):
        yield


@pytest.fixture
async def server() -> AsyncGenerator[FakeCompanion]:
    srv = FakeCompanion()
    await srv.start()
    yield srv
    await srv.stop()


@pytest.fixture
def entry(server: FakeCompanion) -> MockConfigEntry:
    return MockConfigEntry(
        domain=DOMAIN,
        unique_id=CID,
        title="127.0.0.1",
        data={"host": "127.0.0.1", "port": server.port, "token": TOKEN},
    )
