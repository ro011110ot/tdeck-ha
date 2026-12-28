"""Mock of the Home Assistant WebSocket API. Never contacts a real instance.

Run with: uv run mock_ha.py --port 8123
The access token is "mock-token". Service calls change the mock states and are printed.
"""

import argparse
import asyncio
import json
from copy import deepcopy
from pathlib import Path
from typing import Any

from websockets.asyncio.server import Server, ServerConnection, serve
from websockets.exceptions import ConnectionClosed

FIXTURES = Path(__file__).parent / "fixtures"
TOKEN = "mock-token"
Json = dict[str, Any]


def load(name: str) -> Any:
    """Read one fixture."""
    return json.loads((FIXTURES / f"{name}.json").read_text())


def large_config(size: int) -> Json:
    """Return a dashboard whose JSON has at least the given size in bytes."""
    cards = [
        {"type": "tile", "entity": f"sensor.big_{i}", "name": "x" * 60}
        for i in range(size // 100)
    ]
    return {"views": [{"title": "Large", "cards": cards}]}


class MockHomeAssistant:
    """State and behaviour of the mock."""

    def __init__(self) -> None:
        self.states: Json = load("states")
        self.dashboards: Json = load("dashboards")
        self.registry: Json = load("registry")
        self.calls: list[Json] = []
        self.logins = 0
        self.starting = False  # Dashboards are not loaded yet.
        self.silent = False  # Accepts messages, but never answers.
        self.rejected_services: set[str] = set()
        self._sockets: dict[ServerConnection, dict[int, list[str]]] = {}
        self._server: Server | None = None
        self.port = 0

    async def start(self, port: int = 0) -> None:
        """Listen on localhost."""
        self._server = await serve(self._session, "127.0.0.1", port or self.port)
        self.port = self._server.sockets[0].getsockname()[1]

    async def stop(self) -> None:
        """Stop listening and drop all connections."""
        if self._server:
            self._server.close()
            await self._server.wait_closed()
            self._server = None

    async def set_state(self, entity_id: str, state: str, **attributes: Any) -> None:
        """Change a state and tell all subscribers."""
        entity = self.states[entity_id]
        entity["s"] = state
        entity["a"].update(attributes)
        change = {"c": {entity_id: {"+": {"s": state, "a": attributes}}}}
        for socket, subscriptions in list(self._sockets.items()):
            for number, entity_ids in subscriptions.items():
                if entity_id in entity_ids:
                    await self._send_event(socket, number, change)

    async def _send_event(
        self, socket: ServerConnection, number: int, event: Json
    ) -> None:
        message = {"id": number, "type": "event", "event": event}
        try:
            await socket.send(json.dumps(message))
        except ConnectionClosed:
            pass

    async def _session(self, socket: ServerConnection) -> None:
        self._sockets[socket] = {}
        try:
            version = {"ha_version": "2026.12.3"}
            await socket.send(json.dumps({"type": "auth_required"} | version))
            login = json.loads(await socket.recv())
            self.logins += 1
            if login != {"type": "auth", "access_token": TOKEN}:
                await socket.send(json.dumps({"type": "auth_invalid"}))
                return
            await socket.send(json.dumps({"type": "auth_ok"} | version))
            last_id = 0
            async for raw in socket:
                message = json.loads(raw)
                if self.silent:
                    continue
                if message["id"] <= last_id:
                    await self._error(socket, message, "id_reuse", "Id reused")
                    continue
                last_id = message["id"]
                await self._handle(socket, message)
        except ConnectionClosed:
            pass
        finally:
            del self._sockets[socket]

    async def _error(
        self, socket: ServerConnection, message: Json, code: str, text: str
    ) -> None:
        error = {"code": code, "message": text}
        answer = {"id": message["id"], "type": "result", "success": False}
        await socket.send(json.dumps(answer | {"error": error}))

    async def _handle(self, socket: ServerConnection, message: Json) -> None:
        kind, result = message["type"], None
        if kind == "ping":
            await socket.send(json.dumps({"id": message["id"], "type": "pong"}))
            return
        if kind.startswith("lovelace/") and self.starting:
            await self._error(socket, message, "unknown_command", "Unknown command.")
            return
        if kind == "lovelace/dashboards/list":
            result = self.dashboards["list"]
        elif kind == "lovelace/config":
            result = self.dashboards["configs"].get(message.get("url_path") or "")
            if result is None:
                await self._error(
                    socket, message, "config_not_found", "No config found."
                )
                return
        elif kind == "config/area_registry/list":
            result = self.registry["areas"]
        elif kind == "config/device_registry/list":
            result = self.registry["devices"]
        elif kind == "config/entity_registry/list_for_display":
            result = self.registry["entities"]
        elif kind == "unsubscribe_events":
            self._sockets[socket].pop(message["subscription"], None)
        elif kind == "call_service":
            service = f"{message['domain']}.{message['service']}"
            self.calls.append(message)
            print("call", service, message.get("target"), message.get("service_data"))
            if service in self.rejected_services:
                await self._error(socket, message, "unauthorized", "Unauthorized")
                return
        elif kind != "subscribe_entities":
            await self._error(socket, message, "unknown_command", "Unknown command.")
            return
        answer = {"id": message["id"], "type": "result", "success": True}
        await socket.send(json.dumps(answer | {"result": result}))
        if kind == "subscribe_entities":
            entity_ids = message["entity_ids"]
            if not entity_ids:
                raise ValueError("The client subscribed to all entities")
            self._sockets[socket][message["id"]] = entity_ids
            known = {i: self.states[i] for i in entity_ids if i in self.states}
            await self._send_event(socket, message["id"], {"a": deepcopy(known)})
        elif kind == "call_service":
            await self._apply(message)

    async def _apply(self, message: Json) -> None:
        """Change states like the real services do, as far as the tests need it."""
        entity_id = (message.get("target") or message.get("service_data") or {}).get(
            "entity_id"
        )
        if entity_id not in self.states:
            return
        old = self.states[entity_id]["s"]
        new = {
            "toggle": "off" if old == "on" else "on",
            "turn_on": "on",
            "turn_off": "off",
            "lock": "locked",
            "unlock": "unlocked",
        }.get(message["service"])
        if new:
            await self.set_state(entity_id, new)


async def _run(port: int) -> None:
    mock = MockHomeAssistant()
    await mock.start(port)
    print(f"Mock Home Assistant on ws://127.0.0.1:{mock.port}/api/websocket")
    await asyncio.Event().wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8123)
    try:
        asyncio.run(_run(parser.parse_args().port))
    except KeyboardInterrupt:
        pass
