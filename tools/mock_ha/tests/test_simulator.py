"""End-to-end tests: the simulator against the mock. Screenshots go to sim/build/shots.

Build the simulator first, see README.md.
"""

import asyncio
from collections.abc import Awaitable, Callable
from pathlib import Path

import pytest
from PIL import Image

from mock_ha import MockHomeAssistant, large_config

ROOT = Path(__file__).parents[3]
SIMULATOR = ROOT / "sim/build/tdeck_sim"
SHOTS = ROOT / "sim/build/shots"
Scenario = Callable[[MockHomeAssistant], Awaitable[None]]


def simulate(
    mock: MockHomeAssistant,
    dashboard: str | None,
    *commands: str,
    token: str = "mock-token",
    scenario: Scenario | None = None,
) -> None:
    """Run the simulator with commands, and the scenario at the same time."""

    async def run() -> None:
        await mock.start()
        url = f"ws://127.0.0.1:{mock.port}/api/websocket"
        arguments = [url, *([dashboard] if dashboard else []), "--", *commands]
        process = await asyncio.create_subprocess_exec(
            SIMULATOR,
            *arguments,
            cwd=SHOTS,
            env={"SIM_TOKEN": token},
            stderr=asyncio.subprocess.PIPE,
        )
        try:
            async with asyncio.timeout(50), asyncio.TaskGroup() as group:
                output = group.create_task(process.communicate())
                if scenario:
                    group.create_task(scenario(mock))
        finally:
            if process.returncode is None:
                process.kill()
            await mock.stop()
        assert process.returncode == 0, output.result()[1].decode()

    SHOTS.mkdir(parents=True, exist_ok=True)
    asyncio.run(run())
    names = [c.removeprefix("shot ") for c in commands if c.startswith("shot ")]
    for shot in (SHOTS / name for name in names):
        image = Image.open(shot)
        image.resize((640, 480), Image.Resampling.NEAREST).save(
            shot.with_suffix(".png")
        )
        shot.unlink()


def services(mock: MockHomeAssistant) -> list[str]:
    """Return the names of all called services."""
    return [f"{call['domain']}.{call['service']}" for call in mock.calls]


def test_rooms() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-rooms",
        "see 70 %",
        "see 20.6° / 21.5°",
        "shot rooms.ppm",
        "key down",
        "key down",
        "key down",
        "key down",
        "key down",
        "key down",
        "key down",
        "key down",
        "shot rooms_bottom.ppm",
    )
    assert not mock.calls


def test_toggle_by_touch_and_trackball() -> None:
    mock = MockHomeAssistant()
    # The first row of the weekly schedule, first by touch and then by trackball.
    simulate(
        mock,
        "dashboard-week",
        "see 06:30",
        "shot week.ppm",
        "touch 100 102",
        "wait 200",
        "key down",
        "key down",
        "key enter",
        "wait 200",
        "shot week_focus.ppm",
    )
    assert services(mock) == ["input_boolean.toggle", "input_boolean.toggle"]
    targets = {call["target"]["entity_id"] for call in mock.calls}
    assert targets == {"input_boolean.monday_active"}


def test_confirmation_can_be_cancelled() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-rooms",
        "see Gute Nacht",
        *["key down"] * 4,
        "key enter",
        "see Gute Nacht starten?",
        "shot confirm.ppm",
        "key enter",
        "gone Gute Nacht starten?",
        "wait 100",
    )
    assert not mock.calls


def test_confirmation_runs_the_action() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-rooms",
        "see Gute Nacht",
        *["key down"] * 4,
        "key enter",
        "see Gute Nacht starten?",
        "key down",
        "key enter",
        "wait 200",
    )
    assert services(mock) == ["script.toggle"]


def test_details_and_menu() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-system",
        "see 23.4 %",
        "shot system.ppm",
        "key down",
        "key enter",
        "see sensor.cpu",
        "shot details.ppm",
        "key back",
        "gone sensor.cpu",
        "key menu",
        "see Karte",
        "shot menu.ppm",
        *["key down"] * 3,
        "key enter",
        "see Montag",
    )


def test_live_update_and_visibility() -> None:
    mock = MockHomeAssistant()

    async def scenario(mock: MockHomeAssistant) -> None:
        await asyncio.sleep(1)
        await mock.set_state("climate.living_room", "heat", temperature=18)
        await mock.set_state("input_boolean.guest_mode", "on")

    simulate(
        mock,
        "dashboard-rooms",
        "see Wecker",
        "see 20.6° / 18°",
        "gone Wecker",
        scenario=scenario,
    )


def test_areas_replace_strategy_and_missing_config() -> None:
    for dashboard in (None, "map"):
        simulate(
            MockHomeAssistant(),
            dashboard,
            "see Wohnzimmer",
            "see 70 %",
            "gone CPU",
            "key next",
            "see 21.5 °C",
            f"shot areas_{dashboard}.ppm",
        )


def test_wrong_token_is_tried_once() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        None,
        "see rejected the access token",
        "wait 2500",
        "shot wrong_token.ppm",
        token="wrong",
    )
    assert mock.logins == 1


def test_home_assistant_restart() -> None:
    mock = MockHomeAssistant()

    async def scenario(mock: MockHomeAssistant) -> None:
        await asyncio.sleep(1.5)
        await mock.stop()
        await asyncio.sleep(2)
        mock.starting = True
        mock.states["climate.living_room"]["a"]["temperature"] = 17
        await mock.start()
        await asyncio.sleep(4)
        mock.starting = False

    simulate(
        mock,
        "dashboard-rooms",
        "see 20.6° / 21.5°",
        "wait 2000",
        "shot offline.ppm",
        "see is starting",
        "shot starting.ppm",
        "wait 3000",
        "see 20.6° / 17°",
        scenario=scenario,
    )


def test_too_large_dashboard() -> None:
    mock = MockHomeAssistant()
    mock.dashboards["configs"]["big"] = large_config(600_000)
    simulate(mock, "big", "see too large", "shot too_large.ppm")


def test_large_dashboard_is_cut() -> None:
    mock = MockHomeAssistant()
    mock.dashboards["configs"]["big"] = large_config(60_000)
    simulate(mock, "big", "see Only the first 200 items")


def test_rejected_action_is_shown() -> None:
    mock = MockHomeAssistant()
    mock.rejected_services = {"input_boolean.toggle"}
    simulate(
        mock,
        "dashboard-week",
        "see 06:30",
        "touch 100 102",
        "see Not allowed",
        "shot not_allowed.ppm",
    )


@pytest.mark.parametrize(
    ("direction", "expected"), [("left", "empty"), ("right", "empty")]
)
def test_swipe_changes_the_view(direction: str, expected: str) -> None:
    simulate(
        MockHomeAssistant(),
        "dashboard-rooms",
        "see Deckenlicht",
        f"swipe {direction}",
        f"see {expected}",
    )
