"""Tests against a mock Home Assistant server."""

import asyncio
import json
from pathlib import Path
from typing import Any

import pytest
from websockets.asyncio.server import ServerConnection, serve

import ha_probe

BIG = {"views": [{"cards": [{"type": "markdown", "content": "x" * 2_000_000}]}]}
MIXED = {
    "views": [
        {
            "sections": [
                {
                    "cards": [
                        {
                            "type": "tile",
                            "entity": "light.a",
                            "tap_action": {"action": "toggle"},
                        },
                        {"type": "custom:mushroom", "entity": "light.b"},
                    ]
                },
                {"strategy": {"type": "area"}},
            ]
        },
        {
            "cards": [
                {
                    "type": "vertical-stack",
                    "cards": [
                        {
                            "type": "entities",
                            "entities": ["light.a", {"entity": "sensor.c"}],
                        },
                        {"type": "conditional", "card": {"type": "gauge"}},
                    ],
                }
            ]
        },
    ]
}
CONFIGS = {"big": BIG, "mixed": MIXED, "auto": {"strategy": {"type": "home"}}}


async def _mock(socket: ServerConnection) -> None:
    await socket.send(json.dumps({"type": "auth_required"}))
    if json.loads(await socket.recv())["access_token"] != "good":
        await socket.send(json.dumps({"type": "auth_invalid"}))
        return
    await socket.send(json.dumps({"type": "auth_ok", "ha_version": "2027.1.0"}))
    async for raw in socket:
        msg = json.loads(raw)
        reply: dict[str, Any] = {"id": msg["id"], "type": "result", "success": True}
        match msg["type"]:
            case "auth/current_user":
                reply["result"] = {"is_admin": False}
            case "lovelace/dashboards/list":
                reply["result"] = [{"url_path": p, "title": p} for p in CONFIGS]
            case "lovelace/config" if msg["url_path"] in CONFIGS:
                reply["result"] = CONFIGS[msg["url_path"]]
            case "lovelace/config":
                reply |= {"success": False, "error": {"code": "config_not_found"}}
            case "repairs/list_issues":
                reply["result"] = {"issues": [{}, {}]}
            case _:
                reply["result"] = []
        await socket.send(json.dumps(reply))


def _probe(token: str) -> dict[str, Any]:
    async def run() -> dict[str, Any]:
        async with serve(_mock, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            return await ha_probe.run_probe(f"ws://127.0.0.1:{port}", token)

    return asyncio.run(run())


def test_survey_counts_nested_cards_and_strategies() -> None:
    survey = ha_probe.survey_config(MIXED)
    assert survey.views == 2
    assert survey.cards == {
        "tile": 1,
        "custom:mushroom": 1,
        "vertical-stack": 1,
        "entities": 1,
        "conditional": 1,
        "gauge": 1,
    }
    assert survey.strategies == {"section: area": 1}
    assert survey.actions == {"tap_action: toggle": 1}
    assert survey.entities == {"light.a", "light.b", "sensor.c"}


def test_probe_against_mock() -> None:
    report = _probe("good")
    default, big, _, auto = report["dashboards"]
    assert default["error"] == "config_not_found"
    assert big["bytes"] > 2_000_000
    assert auto["strategies"] == {"dashboard: home": 1}
    assert report["other_responses"]["repairs/list_issues"]["items"] == 2
    assert "Custom cards: 1 of 7" in ha_probe.format_report(report)


def test_wrong_token_is_reported_without_the_token() -> None:
    with pytest.raises(ha_probe.ProbeError, match="Token rejected") as info:
        _probe("wrong-secret")
    assert "wrong-secret" not in str(info.value)


@pytest.mark.parametrize("kind", ["call_service", "lovelace/config/save"])
def test_writing_commands_are_refused(kind: str) -> None:
    client = ha_probe.Client(None)  # type: ignore[arg-type]
    with pytest.raises(ha_probe.ProbeError, match="not read-only"):
        asyncio.run(client.command(kind))


def test_websocket_url() -> None:
    url = ha_probe.websocket_url("https://ha.example:8123/")
    assert url == "wss://ha.example:8123/api/websocket"
    for bad in ("", "ha.example", "https://user:pw@ha.example"):
        with pytest.raises(ha_probe.ProbeError):
            ha_probe.websocket_url(bad)


def test_token_file_must_be_private(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    path = tmp_path / "token"
    path.write_text("secret\n")
    monkeypatch.delenv("HA_TOKEN", raising=False)
    monkeypatch.setenv("HA_TOKEN_FILE", str(path))
    path.chmod(0o644)
    with pytest.raises(ha_probe.ProbeError, match="chmod 600"):
        ha_probe.read_token()
    path.chmod(0o600)
    assert ha_probe.read_token() == "secret"
