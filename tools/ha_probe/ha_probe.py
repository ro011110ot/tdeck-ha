"""Read-only survey of the dashboards of a Home Assistant instance.

Configuration comes from the environment:
  HA_URL         for example https://homeassistant.local:8123
  HA_TOKEN       access token, or
  HA_TOKEN_FILE  file with the token (default: ~/.config/tdeck-ha/token)
  HA_CA_FILE     optional CA certificate for a private CA
"""

import argparse
import asyncio
import json
import os
import ssl
import stat
import sys
from collections import Counter
from collections.abc import Iterator
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit

from websockets.asyncio.client import ClientConnection, connect

# The client refuses everything else, so this tool cannot change anything.
READ_ONLY_COMMANDS = frozenset(
    {
        "auth/current_user",
        "config/area_registry/list",
        "get_config",
        "get_services",
        "lovelace/config",
        "lovelace/dashboards/list",
        "repairs/list_issues",
    }
)
DEFAULT_TOKEN_FILE = Path("~/.config/tdeck-ha/token")
MAX_MESSAGE_BYTES = 32 * 1024 * 1024
TIMEOUT_S = 20


class ProbeError(Exception):
    """An error with a message for the user."""


class CommandError(ProbeError):
    """Home Assistant answered a command with an error."""

    def __init__(self, code: str, message: str) -> None:
        super().__init__(f"{code}: {message}")
        self.code = code


@dataclass
class Survey:
    """What one dashboard configuration contains."""

    views: int = 0
    cards: Counter[str] = field(default_factory=Counter)
    strategies: Counter[str] = field(default_factory=Counter)
    actions: Counter[str] = field(default_factory=Counter)
    entities: set[str] = field(default_factory=set)


class Client:
    """Minimal WebSocket client that only sends read-only commands."""

    def __init__(self, socket: ClientConnection) -> None:
        self._socket = socket
        self._last_id = 0

    async def _receive(self) -> tuple[dict[str, Any], int]:
        raw = await asyncio.wait_for(self._socket.recv(), TIMEOUT_S)
        data = raw.encode() if isinstance(raw, str) else raw
        return json.loads(data), len(data)

    async def authenticate(self, token: str) -> str:
        """Log in and return the Home Assistant version."""
        hello, _ = await self._receive()
        if hello.get("type") != "auth_required":
            raise ProbeError("This is not a Home Assistant WebSocket endpoint")
        await self._socket.send(json.dumps({"type": "auth", "access_token": token}))
        answer, _ = await self._receive()
        if answer.get("type") != "auth_ok":
            raise ProbeError("Token rejected. Not retrying: HA may ban this address")
        return str(answer.get("ha_version", "unknown"))

    async def command(self, kind: str, **params: Any) -> tuple[Any, int]:
        """Send one command and return its result and the response size."""
        if kind not in READ_ONLY_COMMANDS:
            raise ProbeError(f"Refusing command that is not read-only: {kind}")
        self._last_id += 1
        request = {"id": self._last_id, "type": kind, **params}
        await self._socket.send(json.dumps(request))
        while True:
            answer, size = await self._receive()
            if answer.get("id") == self._last_id and answer.get("type") == "result":
                break
        if not answer.get("success"):
            error = answer.get("error", {})
            raise CommandError(
                error.get("code", "unknown"), error.get("message", "no message")
            )
        return answer.get("result"), size


def _dicts(value: Any) -> list[dict[str, Any]]:
    if not isinstance(value, list):
        return []
    return [item for item in value if isinstance(item, dict)]


def _entity_ids(card: dict[str, Any]) -> Iterator[str]:
    if isinstance(card.get("entity"), str):
        yield card["entity"]
    entities = card.get("entities")
    for item in entities if isinstance(entities, list) else []:
        if isinstance(item, str):
            yield item
        elif isinstance(item, dict) and isinstance(item.get("entity"), str):
            yield item["entity"]


def _survey_card(card: dict[str, Any], survey: Survey) -> None:
    survey.cards[str(card.get("type", "(missing type)"))] += 1
    survey.entities.update(_entity_ids(card))
    for key in ("tap_action", "hold_action"):
        action = card.get(key)
        if isinstance(action, dict):
            survey.actions[f"{key}: {action.get('action', '(missing)')}"] += 1
    for child in _dicts(card.get("cards")):
        _survey_card(child, survey)
    # Conditional and many custom cards wrap a single card.
    if isinstance(card.get("card"), dict):
        _survey_card(card["card"], survey)


def _survey_container(container: dict[str, Any], level: str, survey: Survey) -> None:
    if isinstance(container.get("strategy"), dict):
        name = container["strategy"].get("type", "(missing type)")
        survey.strategies[f"{level}: {name}"] += 1
    for card in _dicts(container.get("cards")):
        _survey_card(card, survey)
    for section in _dicts(container.get("sections")):
        _survey_container(section, "section", survey)


def survey_config(config: dict[str, Any]) -> Survey:
    """Count views, cards, strategies, actions and entities."""
    survey = Survey()
    if isinstance(config.get("strategy"), dict):
        name = config["strategy"].get("type", "(missing type)")
        survey.strategies[f"dashboard: {name}"] += 1
    for view in _dicts(config.get("views")):
        survey.views += 1
        _survey_container(view, "view", survey)
    return survey


async def _survey_dashboard(
    client: Client, url_path: str | None, title: str
) -> dict[str, Any]:
    entry: dict[str, Any] = {"url_path": url_path, "title": title}
    try:
        config, size = await client.command("lovelace/config", url_path=url_path)
    except CommandError as err:
        return entry | {"error": err.code}
    survey = survey_config(config if isinstance(config, dict) else {})
    return entry | {
        "bytes": size,
        "views": survey.views,
        "entities": len(survey.entities),
        "cards": dict(survey.cards.most_common()),
        "strategies": dict(survey.strategies),
        "actions": dict(survey.actions.most_common()),
    }


async def _count(client: Client, kind: str, key: str | None = None) -> dict[str, Any]:
    try:
        result, size = await client.command(kind)
    except CommandError as err:
        return {"error": err.code}
    items = result.get(key, []) if key else result
    return {"items": len(items), "bytes": size}


async def run_probe(
    ws_url: str, token: str, ssl_context: ssl.SSLContext | None = None
) -> dict[str, Any]:
    """Survey one instance and return the report."""
    async with connect(
        ws_url, ssl=ssl_context, max_size=MAX_MESSAGE_BYTES, open_timeout=TIMEOUT_S
    ) as socket:
        client = Client(socket)
        report: dict[str, Any] = {"ha_version": await client.authenticate(token)}
        user, _ = await client.command("auth/current_user")
        report["is_admin"] = bool(user.get("is_admin"))
        dashboards, size = await client.command("lovelace/dashboards/list")
        report["dashboard_list_bytes"] = size
        targets = [(None, "(default)")]
        targets += [(d["url_path"], str(d.get("title", ""))) for d in dashboards]
        report["dashboards"] = [
            await _survey_dashboard(client, path, title) for path, title in targets
        ]
        report["other_responses"] = {
            "config/area_registry/list": await _count(
                client, "config/area_registry/list"
            ),
            "get_services": await _count(client, "get_services"),
            "repairs/list_issues": await _count(
                client, "repairs/list_issues", "issues"
            ),
        }
        return report


def websocket_url(base_url: str) -> str:
    """Turn the Home Assistant base URL into its WebSocket URL."""
    parts = urlsplit(base_url)
    schemes = {"http": "ws", "https": "wss"}
    if parts.scheme not in schemes or not parts.hostname:
        raise ProbeError("HA_URL must look like https://host:8123")
    if parts.username or parts.password:
        raise ProbeError("HA_URL must not contain credentials")
    path = parts.path.rstrip("/")
    return f"{schemes[parts.scheme]}://{parts.netloc}{path}/api/websocket"


def read_token() -> str:
    """Read the token from the environment or a private file."""
    if token := os.environ.get("HA_TOKEN", "").strip():
        return token
    path = Path(os.environ.get("HA_TOKEN_FILE") or DEFAULT_TOKEN_FILE).expanduser()
    if not path.is_file():
        raise ProbeError(f"No token: set HA_TOKEN or create {path}")
    if path.stat().st_mode & (stat.S_IRWXG | stat.S_IRWXO):
        raise ProbeError(f"Token file is readable by others: run chmod 600 {path}")
    if not (token := path.read_text().strip()):
        raise ProbeError(f"Token file is empty: {path}")
    return token


def _joined(counts: dict[str, int]) -> str:
    return ", ".join(f"{name} x{n}" for name, n in counts.items()) or "-"


def format_report(report: dict[str, Any]) -> str:
    """Render the report as text."""
    lines = [
        f"Home Assistant {report['ha_version']}, admin token: {report['is_admin']}"
    ]
    total: Counter[str] = Counter()
    for item in report["dashboards"]:
        lines.append(f"\n{item['title']} [{item['url_path'] or 'default'}]")
        if "error" in item:
            lines.append(f"  no stored config: {item['error']}")
            continue
        total.update(item["cards"])
        lines += [
            (
                f"  {item['bytes']} bytes, {item['views']} views, "
                f"{item['entities']} entities"
            ),
            f"  cards: {_joined(item['cards'])}",
            f"  strategies: {_joined(item['strategies'])}",
            f"  actions: {_joined(item['actions'])}",
        ]
    custom = {k: n for k, n in total.items() if k.startswith("custom:")}
    lines += [
        f"\nAll cards: {_joined(dict(total.most_common()))}",
        f"Custom cards: {sum(custom.values())} of {total.total()}",
        "\nOther responses:",
    ]
    lines += [f"  {k}: {v}" for k, v in report["other_responses"].items()]
    return "\n".join(lines)


def main() -> int:
    """Run the command line tool."""
    parser = argparse.ArgumentParser(description="Read-only dashboard survey")
    parser.add_argument("--json", type=Path, help="also write the report as JSON")
    args = parser.parse_args()
    try:
        ws_url = websocket_url(os.environ.get("HA_URL", ""))
        context = None
        if ws_url.startswith("wss:"):
            context = ssl.create_default_context(cafile=os.environ.get("HA_CA_FILE"))
        else:
            print("Warning: unencrypted connection, token is sent in clear text")
        report = asyncio.run(run_probe(ws_url, read_token(), context))
    except TimeoutError:
        print("Error: Home Assistant did not answer in time", file=sys.stderr)
        return 1
    except (ProbeError, OSError) as err:
        print(f"Error: {err}", file=sys.stderr)
        return 1
    print(format_report(report))
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(report, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
