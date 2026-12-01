"""Integration gegen den Fake-Companion."""

from __future__ import annotations

import asyncio

import pytest
from pytest_homeassistant_custom_component.common import MockConfigEntry

from homeassistant.config_entries import ConfigEntryState, SOURCE_USER, SOURCE_ZEROCONF
from homeassistant.core import HomeAssistant
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from custom_components.cinebridge.const import DOMAIN

from fake_server import CID, FX, TOKEN, FakeCompanion

U = f"{FX}::a6DF"


async def setup(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()


async def wait_state(hass: HomeAssistant, entity_id: str, expected: str, tries: int = 60) -> None:
    for _ in range(tries):
        await hass.async_block_till_done()
        st = hass.states.get(entity_id)
        if st and st.state == expected:
            return
        await asyncio.sleep(0.05)
    raise AssertionError(f"{entity_id}: {hass.states.get(entity_id)} != {expected}")


# --- Config-Flow -------------------------------------------------------------


async def test_user_flow(hass: HomeAssistant, server: FakeCompanion) -> None:
    res = await hass.config_entries.flow.async_init(DOMAIN, context={"source": SOURCE_USER})
    assert res["type"] is FlowResultType.FORM
    res = await hass.config_entries.flow.async_configure(
        res["flow_id"], {"host": "127.0.0.1", "port": server.port, "token": TOKEN}
    )
    assert res["type"] is FlowResultType.CREATE_ENTRY
    assert res["result"].unique_id == CID
    await hass.async_block_till_done()


async def test_user_flow_errors(hass: HomeAssistant, server: FakeCompanion) -> None:
    res = await hass.config_entries.flow.async_init(DOMAIN, context={"source": SOURCE_USER})
    res = await hass.config_entries.flow.async_configure(
        res["flow_id"], {"host": "127.0.0.1", "port": server.port, "token": "falsch"}
    )
    assert res["errors"] == {"base": "invalid_auth"}
    res = await hass.config_entries.flow.async_configure(
        res["flow_id"], {"host": "127.0.0.1", "port": 1, "token": TOKEN}
    )
    assert res["errors"] == {"base": "cannot_connect"}


def _zc(
    port: int, props: dict | None = None, ips: tuple[str, ...] = ("127.0.0.1",)
) -> ZeroconfServiceInfo:
    return ZeroconfServiceInfo(
        ip_address=ips[0], ip_addresses=list(ips), hostname="htpc.local.",
        name="CineBridge._cinebridge._tcp.local.", port=port, type="_cinebridge._tcp.local.",
        properties=props or {},
    )


async def test_zeroconf_flow(hass: HomeAssistant, server: FakeCompanion) -> None:
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=_zc(server.port)
    )
    assert res["step_id"] == "zeroconf_confirm"
    res = await hass.config_entries.flow.async_configure(res["flow_id"], {"token": TOKEN})
    assert res["type"] is FlowResultType.CREATE_ENTRY
    assert res["data"] == {"host": "127.0.0.1", "port": server.port, "token": TOKEN}
    await hass.async_block_till_done()


@pytest.fixture
def only_loopback(monkeypatch: pytest.MonkeyPatch) -> None:
    """Andere Adressen als 127.0.0.1 gelten als unerreichbar (pytest-socket sperrt sie)."""
    from custom_components.cinebridge import config_flow

    real = config_flow.async_host_reachable

    async def fake(host: str, port: int, timeout: float = 3.0) -> bool:
        return host == "127.0.0.1" and await real(host, port, timeout)

    monkeypatch.setattr(config_flow, "async_host_reachable", fake)


async def test_zeroconf_keeps_working_host(
    hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry, only_loopback: None
) -> None:
    """Ein erreichbarer (z. B. manuell gesetzter) Host wird nicht überschrieben."""
    entry.add_to_hass(hass)
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF},
        data=_zc(9999, {"id": CID}, ("127.0.0.2",)),
    )
    assert res["type"] is FlowResultType.ABORT
    assert res["reason"] == "already_configured"
    assert entry.data["host"] == "127.0.0.1"
    assert entry.data["port"] == server.port


async def test_zeroconf_updates_unreachable_host(
    hass: HomeAssistant, server: FakeCompanion, only_loopback: None
) -> None:
    """Aktueller Host tot: die erreichbare der angekündigten Adressen gewinnt."""
    entry = MockConfigEntry(
        domain=DOMAIN, unique_id=CID, title="alt",
        data={"host": "127.0.0.1", "port": 1, "token": TOKEN},
    )
    entry.add_to_hass(hass)  # nicht geladen
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF},
        # 192.0.2.1 (TEST-NET) ist nicht erreichbar; 127.0.0.1 antwortet.
        data=_zc(server.port, {"id": CID}, ("192.0.2.1", "127.0.0.1")),
    )
    assert res["type"] is FlowResultType.ABORT
    assert res["reason"] == "already_configured"
    assert entry.data["host"] == "127.0.0.1"
    assert entry.data["port"] == server.port


async def test_zeroconf_no_reachable_address(hass: HomeAssistant, server: FakeCompanion) -> None:
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=_zc(1, {"id": CID}, ("127.0.0.1",))
    )
    assert res["type"] is FlowResultType.ABORT
    assert res["reason"] == "cannot_connect"


async def test_zeroconf_unreachable_does_not_touch_entry(
    hass: HomeAssistant, server: FakeCompanion
) -> None:
    entry = MockConfigEntry(
        domain=DOMAIN, unique_id=CID, title="alt",
        data={"host": "127.0.0.1", "port": 1, "token": TOKEN},
    )
    entry.add_to_hass(hass)
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF}, data=_zc(2, {"id": CID}, ("127.0.0.1",))
    )
    assert res["reason"] == "cannot_connect"
    assert entry.data["port"] == 1


async def test_zeroconf_prefers_reachable_of_multiple(hass: HomeAssistant, server: FakeCompanion, only_loopback: None) -> None:
    res = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": SOURCE_ZEROCONF},
        data=_zc(server.port, None, ("192.0.2.1", "127.0.0.1")),
    )
    assert res["step_id"] == "zeroconf_confirm"
    res = await hass.config_entries.flow.async_configure(res["flow_id"], {"token": TOKEN})
    assert res["data"]["host"] == "127.0.0.1"
    await hass.async_block_till_done()


async def test_options_flow(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    res = await hass.config_entries.options.async_init(entry.entry_id)
    assert res["type"] is FlowResultType.FORM
    res = await hass.config_entries.options.async_configure(
        res["flow_id"],
        {"categories": ["EINFACHE KONFIGURATION", "ERWEITERT"], "madvr_group": "processing\\Profile Group 1"},
    )
    assert res["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    assert entry.options["categories"] == ["EINFACHE KONFIGURATION", "ERWEITERT"]


# --- Entitäten ---------------------------------------------------------------


async def test_entities_and_defaults(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    assert entry.state is ConfigEntryState.LOADED
    assert hass.states.get("select.madvr_picture_format").state == "Zoom"
    assert hass.states.get("select.reshade_preset").state == "JVC NZ9"
    assert hass.states.get("select.reshade_rauschfilter").state == "mittel"
    assert hass.states.get("sensor.madvr_source_resolution").state == "1920x1080"
    assert hass.states.get("sensor.madvr_detected_image_area").state == "1920x800"
    assert hass.states.get("sensor.madvr_refresh_rate").state == "60.0"
    assert hass.states.get("binary_sensor.madvr_exclusive_mode").state == "on"
    assert hass.states.get("binary_sensor.cinebridge_127_0_0_1_connected").state == "on"
    assert hass.states.get("switch.reshade_all_effects").state == "on"
    # nicht standardmäßig aktive Kategorien / Zoom / Techniken sind deaktiviert
    reg = er.async_get(hass)
    for key in (f"reshade_{FX}_a6DE", f"reshade_{FX}_b001", "madvr_zoom_x", f"reshade_technique_{FX}_nnDYKOREL"):
        e = reg.async_get_entity_id(
            {"reshade_" + FX + "_a6DE": "switch", "reshade_" + FX + "_b001": "number",
             "madvr_zoom_x": "number"}.get(key, "switch"), DOMAIN, f"{CID}_{key}")
        assert e and reg.async_get(e).disabled_by is er.RegistryEntryDisabler.INTEGRATION
    # mehrkomponentige Uniforms erzeugen keine Entität
    assert reg.async_get_entity_id("number", DOMAIN, f"{CID}_reshade_{FX}_c001") is None


async def test_select_sets_value_with_readback(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await hass.services.async_call(
        "select", "select_option",
        {"entity_id": "select.reshade_rauschfilter", "option": "stark"}, blocking=True,
    )
    cmd = server.commands[-1]
    assert cmd["cmd"] == "reshade.set_uniform" and cmd["id"] == U and cmd["value"] == 3
    await wait_state(hass, "select.reshade_rauschfilter", "stark")


async def test_madvr_format_and_preset(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await hass.services.async_call(
        "select", "select_option", {"entity_id": "select.madvr_picture_format", "option": "Format Wechsel"}, blocking=True
    )
    assert server.commands[-1] == {
        "type": "cmd", "req": server.commands[-1]["req"], "cmd": "madvr.activate_profile",
        "group": "processing\\Profile Group 1", "profile": "Format Wechsel",
    }
    await wait_state(hass, "select.madvr_picture_format", "Format Wechsel")
    await hass.services.async_call(
        "select", "select_option", {"entity_id": "select.madvr_picture_format", "option": "Automatisch"}, blocking=True
    )
    await wait_state(hass, "select.madvr_picture_format", "Automatisch")
    await hass.services.async_call(
        "select", "select_option", {"entity_id": "select.reshade_preset", "option": "Kino"}, blocking=True
    )
    assert server.commands[-1]["preset"].endswith("Kino.ini")
    await wait_state(hass, "select.reshade_preset", "Kino")


async def test_switch_and_button(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await hass.services.async_call("switch", "turn_off", {"entity_id": "switch.reshade_all_effects"}, blocking=True)
    await wait_state(hass, "switch.reshade_all_effects", "off")
    await hass.services.async_call("button", "press", {"entity_id": "button.reshade_save_preset"}, blocking=True)
    assert server.commands[-1]["cmd"] == "reshade.save_preset"


async def test_push_patch_updates_state(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await server.patch((f"reshade.uniform:{U}", 4), ("madvr.info", {**server.state["madvr"]["info"], "hdr_output": True}))
    await wait_state(hass, "select.reshade_rauschfilter", "sehr stark")
    await wait_state(hass, "binary_sensor.madvr_hdr_output", "on")


async def test_command_error_raises(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    server.errors["reshade.save_preset"] = "timeout"
    with pytest.raises(HomeAssistantError):
        await hass.services.async_call("button", "press", {"entity_id": "button.reshade_save_preset"}, blocking=True)


async def test_services(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await hass.services.async_call(DOMAIN, "set_shader_value", {"effect": FX, "name": "a6DF", "value": 1}, blocking=True)
    assert server.commands[-1]["id"] == U and server.commands[-1]["value"] == 1
    await hass.services.async_call(DOMAIN, "set_technique", {"technique": f"{FX}::nnDYKOREL", "enabled": False}, blocking=True)
    assert server.commands[-1]["cmd"] == "reshade.set_technique"
    await hass.services.async_call(DOMAIN, "madvr_set_zoom", {"factor_x": 1.2}, blocking=True)
    assert server.commands[-1]["factor_x"] == 1.2
    await hass.services.async_call(DOMAIN, "madvr_osd_message", {"text": "Hallo"}, blocking=True)
    assert server.commands[-1]["ms"] == 3000
    await hass.services.async_call(DOMAIN, "save_preset", {}, blocking=True)
    await hass.services.async_call(DOMAIN, "send_key", {"keys": "ctrl+j"}, blocking=True)
    assert server.commands[-1]["cmd"] == "send_key"
    with pytest.raises(HomeAssistantError):
        await hass.services.async_call(DOMAIN, "set_shader_value", {"value": 1}, blocking=True)


# --- Verbindung ----------------------------------------------------------------


async def test_unavailable_on_loss_and_recovery(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    server.refuse = True
    await server.drop_clients()
    await wait_state(hass, "select.reshade_rauschfilter", "unavailable")
    await wait_state(hass, "binary_sensor.cinebridge_127_0_0_1_connected", "off")
    server.refuse = False
    await wait_state(hass, "select.reshade_rauschfilter", "mittel")
    await wait_state(hass, "binary_sensor.cinebridge_127_0_0_1_connected", "on")


async def test_dead_connection_detected_by_missing_pong(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    server.silent_ping = True
    server.refuse = True  # damit der Wiederaufbau nicht sofort klappt
    await wait_state(hass, "select.reshade_rauschfilter", "unavailable", tries=100)


async def test_addon_missing_makes_sections_unavailable(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    await server.patch(("madvr.available", False))
    await wait_state(hass, "select.madvr_picture_format", "unavailable")
    assert hass.states.get("select.reshade_rauschfilter").state == "mittel"


async def test_shader_reload_adds_entities(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    reshade = server.state["reshade"]
    reshade["uniforms"].append({**reshade["uniforms"][0], "id": f"{FX}::neu", "name": "neu", "label": "Neu"})
    await server.patch(("reshade", reshade))
    await wait_state(hass, "select.reshade_neu", "mittel")
    reshade["uniforms"] = reshade["uniforms"][1:]
    await server.patch(("reshade", reshade))
    await wait_state(hass, "select.reshade_rauschfilter", "unavailable")


async def test_setup_retry_when_unreachable(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    server.refuse = True
    entry.add_to_hass(hass)
    await hass.config_entries.async_setup(entry.entry_id)
    assert entry.state is ConfigEntryState.SETUP_RETRY


async def test_reauth_on_bad_token(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    server.token = "neu"
    entry.add_to_hass(hass)
    await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    assert entry.state is ConfigEntryState.SETUP_ERROR
    flows = hass.config_entries.flow.async_progress_by_handler(DOMAIN)
    assert flows and flows[0]["context"]["source"] == "reauth"
    res = await hass.config_entries.flow.async_configure(flows[0]["flow_id"], {"token": "neu"})
    assert res["type"] is FlowResultType.ABORT and res["reason"] == "reauth_successful"
    await hass.async_block_till_done()
    assert entry.state is ConfigEntryState.LOADED


async def test_unload(hass: HomeAssistant, server: FakeCompanion, entry: MockConfigEntry) -> None:
    await setup(hass, entry)
    assert await hass.config_entries.async_unload(entry.entry_id)
    assert entry.state is ConfigEntryState.NOT_LOADED
    assert hass.states.get("select.reshade_rauschfilter").state == "unavailable"
