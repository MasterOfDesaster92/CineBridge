"""Patch-Logik (reine Funktionen)."""

from custom_components.cinebridge.state import apply_patch, preset_name, rect_size

from fake_server import FX, sample_state


def test_patch_paths() -> None:
    s = sample_state()
    assert apply_patch(s, {"path": f"reshade.uniform:{FX}::a6DF", "value": 4})
    assert s["reshade"]["uniforms"][0]["value"] == 4
    assert apply_patch(s, {"path": f"reshade.uniforms[id={FX}::a6DF].value", "value": 1})
    assert s["reshade"]["uniforms"][0]["value"] == 1
    assert apply_patch(s, {"path": f"reshade.technique:{FX}::nnDYKOREL", "value": False})
    assert s["reshade"]["techniques"][0]["enabled"] is False
    assert apply_patch(s, {"path": "reshade.effects_enabled", "value": False})
    assert apply_patch(s, {"path": "madvr.profile:processing\\Profile Group 1",
                           "value": {"active": "Format Wechsel", "autoselect": True}})
    assert s["madvr"]["profile_groups"][0]["active"] == "Format Wechsel"
    assert apply_patch(s, {"path": "player", "value": {"running": False}})
    assert s["player"] == {"running": False}


def test_unknown_patches_ignored() -> None:
    s = sample_state()
    assert not apply_patch(s, {"path": "reshade.uniform:gibt::es_nicht", "value": 1})
    assert not apply_patch(s, {"path": "irgendwas", "value": 1})
    assert not apply_patch(s, {"path": "player"})


def test_helpers() -> None:
    assert preset_name("C:\\Program Files\\MPC-HC\\JVC NZ9.ini") == "JVC NZ9"
    assert preset_name("/x/Kino.ini") == "Kino"
    assert rect_size([0, 140, 1919, 939]) == (1920, 800)
    assert rect_size(None) is None
