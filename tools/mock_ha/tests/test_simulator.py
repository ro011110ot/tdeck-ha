"""End-to-end tests: the simulator against the mock. Screenshots go to sim/build/shots.

Build the simulator first, see README.md.
"""

import asyncio
import json
import subprocess
import sys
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
    setup: bool = False,
    card: Path | None = None,
    folder: Path | None = None,
    card_language: str | None = None,
    pin: str | None = None,
    pin_failures: int = 0,
) -> str:
    """Run the simulator with commands, and the scenario at the same time.

    With setup the device starts without settings. "{url}" in a command or in the file of
    the SD card (card) becomes the address of the mock. folder is the folder tdeck-ha of
    the card. pin turns the maintenance area on, an empty one is not chosen yet.
    Returns the output.
    """

    async def run() -> str:
        await mock.start()
        url = f"http://127.0.0.1:{mock.port}"
        arguments = [
            "setup" if setup else url,
            *([dashboard] if dashboard else []),
            "--",
            *(command.replace("{url}", url) for command in commands),
        ]
        environment = {"SIM_TOKEN": token, "SIM_SERVER": url}
        if card:
            card.write_text(card.read_text().replace("{url}", url))
            environment["SIM_FILE"] = str(card)
        if folder:
            environment["SIM_CARD"] = str(folder)
        if card_language:
            environment["SIM_LANGUAGE"] = card_language
        if pin is not None:
            environment["SIM_PIN"] = pin
            environment["SIM_PIN_FAILURES"] = str(pin_failures)
        process = await asyncio.create_subprocess_exec(
            SIMULATOR,
            *arguments,
            cwd=SHOTS,
            env=environment,
            stdout=asyncio.subprocess.PIPE,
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
        return output.result()[0].decode()

    SHOTS.mkdir(parents=True, exist_ok=True)
    output = asyncio.run(run())
    names = [c.removeprefix("shot ") for c in commands if c.startswith("shot ")]
    for shot in (SHOTS / name for name in names):
        image = Image.open(shot)
        image.resize((640, 480), Image.Resampling.NEAREST).save(
            shot.with_suffix(".png")
        )
        shot.unlink()
    return output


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


def settings_file(path: Path, **home_assistant: str) -> Path:
    """Write a settings file as on the SD card."""
    settings = {
        "wifi": {"ssid": "Zuhause", "password": "secret-wifi"},
        "home_assistant": {"url": "{url}", "token": "mock-token"} | home_assistant,
    }
    path.write_text(json.dumps(settings))
    return path


def test_setup_on_the_device() -> None:
    output = simulate(
        MockHomeAssistant(),
        None,
        "see With a phone",
        "shot setup_start.ppm",
        "key down",
        "key enter",
        "see Zuhause",
        "shot setup_wifi.ppm",
        "key enter",
        "see Password for Zuhause",
        "type short",
        "key enter",
        "type \r",
        "see at least 8 characters",
        "type -password",
        "shot setup_password.ppm",
        "type \r",
        "see Found in your network",
        "shot setup_server.ppm",
        "key down",
        "key enter",
        "see Access token",
        "type mock-token",
        "type \r",
        "see Choose the dashboard",
        "shot setup_dashboards.ppm",
        "key enter",
        "gone Choose the dashboard",
        "see Wohnzimmer",
        setup=True,
    )
    assert "saved ssid=Zuhause url=http://127.0.0.1" in output


def test_setup_with_a_typed_address() -> None:
    simulate(
        MockHomeAssistant(),
        None,
        "see On this device",
        "key down",
        "key enter",
        "see Gäste-WLAN",
        "key down",
        "key enter",
        "see Enter the address",
        "key enter",
        "see https://|",
        *["type \b"] * len("https://"),
        "type ftp://x",
        "type \r",
        "see Must look like",
        *["type \b"] * len("ftp://x"),
        "type {url}",
        "type \r",
        "see Access token",
        "type wrong",
        "type \r",
        "see token rejected",
        "shot setup_bad_token.ppm",
        "key back",
        "see Enter the address",
        setup=True,
    )


def test_setup_reports_wifi_errors() -> None:
    simulate(
        MockHomeAssistant(),
        None,
        "see On this device",
        "key down",
        "key enter",
        "see Zuhause",
        "key enter",
        "see Password for",
        "type wrongpass",
        "type \r",
        "see login failed",
        "key back",
        "see Zuhause",
        "key down",
        "key down",
        "key enter",
        "type password",
        "type \r",
        "see network not found",
        setup=True,
    )


def test_setup_from_the_card(tmp_path: Path) -> None:
    card = settings_file(tmp_path / "config.json", dashboard="dashboard-week")
    simulate(
        MockHomeAssistant(),
        None,
        "see File on the SD card",
        "key down",
        "key down",
        "key enter",
        "see Choose the dashboard",
        "key enter",
        "see Remove password, token and PIN",
        "shot setup_clean.ppm",
        "key down",
        "key enter",
        "see 06:30",
        setup=True,
        card=card,
    )
    text = card.read_text()
    assert "Zuhause" in text
    assert "secret-wifi" not in text
    assert "mock-token" not in text


def test_setup_from_the_card_names_the_wrong_field(tmp_path: Path) -> None:
    card = settings_file(tmp_path / "config.json", url="homeassistant.local")
    simulate(
        MockHomeAssistant(),
        None,
        "see File on the SD card",
        "key down",
        "key down",
        "key enter",
        "see home_assistant.url: must look like",
        "shot setup_error.ppm",
        setup=True,
        card=card,
    )


def test_setup_with_the_web_page(tmp_path: Path) -> None:
    sent = settings_file(tmp_path / "sent.json")
    output = simulate(
        MockHomeAssistant(),
        None,
        "see With a phone",
        "key enter",
        "see TDeck-HA-1A2B",
        "shot setup_portal.ppm",
        f"submit {sent}",
        "see Choose the dashboard",
        "key enter",
        "see Wohnzimmer",
        "gone Remove password",
        setup=True,
        card=sent,
    )
    assert "portal stopped" in output
    # Fields that the page does not show keep their defaults.
    assert "brightness=12 timeout=60" in output


def test_changed_file_is_offered(tmp_path: Path) -> None:
    card = settings_file(tmp_path / "config.json")
    simulate(
        MockHomeAssistant(),
        "dashboard-week",
        "see 06:30",
        "offer",
        "see was changed",
        "key down",
        "key enter",
        "see Choose the dashboard",
        card=card,
    )


def test_cancelled_setup_keeps_the_old_connection() -> None:
    simulate(
        MockHomeAssistant(),
        "dashboard-week",
        "see 06:30",
        "key menu",
        "see Settings",
        *["key up"] * 12,
        *["key down"] * 12,
        "key enter",
        "see Reset all settings",
        "shot settings.ppm",
        "key enter",
        "see On this device",
        "key down",
        "key enter",
        "see Zuhause",
        "key enter",
        "type wrongpass",
        "type \r",
        "see login failed",
        *["key back"] * 5,
        "gone On this device",
        "see 06:30",
        "touch 100 102",
        "wait 200",
    )


def test_display_settings_are_saved() -> None:
    output = simulate(
        MockHomeAssistant(),
        "dashboard-week",
        "see 06:30",
        "key menu",
        *["key down"] * 12,
        "key enter",
        "see Brightness: 12 of 16",
        "key down",
        "key enter",
        "see Brightness: 16 of 16",
        "key down",
        "key enter",
        "see Display off after 120 s",
        "key down",
        "key down",
        "key enter",
    )
    assert "dashboard=dashboard-week brightness=16 timeout=120" in output


def open_control(row: int) -> list[str]:
    """Return commands that open one row of the dashboard with all controls."""
    return ["see LED-Streifen", *["key down"] * (row + 1), "key hold", "see Back"]


def call_data(mock: MockHomeAssistant) -> list[tuple[str, dict]]:
    """Return service and data of all calls."""
    return [
        (name, call.get("service_data") or {})
        for name, call in zip(services(mock), mock.calls, strict=True)
    ]


CONTROLS = {
    "light": (
        0,
        ["key down", "key right", "key right", "see Brightness: 60 %", "wait 900"],
        [("light.turn_on", {"brightness_pct": 60})],
    ),
    "white": (
        0,
        ["key down", "key down", "key enter", "type 3000\r", "see White: 3000 K"],
        [("light.turn_on", {"color_temp_kelvin": 3000})],
    ),
    "color": (
        0,
        [*["key down"] * 3, "key right", "key enter", "wait 200"],
        [("light.turn_on", {"hs_color": [0, 100]})],
    ),
    "cover": (
        1,
        ["key right", "key right", "key enter", "see Position: 0 %"],
        [("cover.close_cover", {})],
    ),
    "media": (
        2,
        ["key right", "key enter", "key down", "key down", "key left", "wait 900"],
        [
            ("media_player.media_play_pause", {}),
            ("media_player.volume_set", {"volume_level": 0.3}),
        ],
    ),
    "climate": (
        3,
        ["see Target: 21.5°", "key right", "see Target: 22°", "wait 900"],
        [("climate.set_temperature", {"temperature": 22})],
    ),
    "climate_range": (
        4,
        ["see 23° / 19-25°", "key right", "key down", "key left", "wait 900"],
        [
            (
                "climate.set_temperature",
                {"target_temp_low": 20, "target_temp_high": 24},
            )
        ],
    ),
    "climate_mode": (
        4,
        ["key down", "key down", "see Mode: Heat cool", "key enter", "key up"]
        + ["key enter", "see Mode: Off"],
        [("climate.set_hvac_mode", {"hvac_mode": "off"})],
    ),
    "fan": (
        5,
        ["key down", "key right", "see Speed: 75 %", "wait 900"],
        [("fan.set_percentage", {"percentage": 75})],
    ),
    "number": (
        6,
        ["key enter", "type 60\r", "see from 0 to 50", *["type \b"] * 2, "type 7.5\r"],
        [("input_number.set_value", {"value": 7.5})],
    ),
    "select": (
        7,
        ["see Option: Tag", "key enter", "key down", "key enter", "see Option: Nacht"],
        [("input_select.select_option", {"option": "Nacht"})],
    ),
    "date_time": (
        8,
        ["key right", "see Fri 01.01.2027", "key down", "key left", "wait 900"],
        [("input_datetime.set_datetime", {"datetime": "2027-01-01 07:00:00"})],
    ),
    "time": (
        9,
        ["key enter", "type 25:00\r", "see like 06:30", *["type \b"] * 5]
        + ["type 7:45\r", "see Hour: 07", "see Minute: 45"],
        [("input_datetime.set_datetime", {"time": "07:45:00"})],
    ),
    "scene": (10, ["key enter", "wait 200"], [("scene.turn_on", {})]),
}


@pytest.mark.parametrize("name", CONTROLS)
def test_control(name: str) -> None:
    mock = MockHomeAssistant()
    row, commands, expected = CONTROLS[name]
    simulate(
        mock,
        "dashboard-controls",
        *open_control(row),
        f"shot control_{name}.ppm",
        *commands,
        "wait 1000",
        "key back",
        "wait 200",
    )
    assert call_data(mock) == expected


def test_control_by_touch() -> None:
    mock = MockHomeAssistant()
    # Brightness: plus, then the middle of the bar. After that a colour.
    simulate(
        mock,
        "dashboard-controls",
        *open_control(0),
        "touch 300 150",
        "see Brightness: 55 %",
        "wait 900",
        "touch 160 150",
        "see Brightness: 50 %",
        "wait 900",
        "shot control_touch.ppm",
    )
    assert call_data(mock) == [
        ("light.turn_on", {"brightness_pct": 55}),
        ("light.turn_on", {"brightness_pct": 50}),
    ]


def test_last_change_is_sent_when_the_page_is_closed() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-controls",
        *open_control(3),
        "key right",
        "key back",
        "wait 300",
    )
    assert call_data(mock) == [("climate.set_temperature", {"temperature": 22})]


def test_refused_value_is_taken_back() -> None:
    mock = MockHomeAssistant()
    mock.rejected_services = {"climate.set_temperature"}
    simulate(
        mock,
        "dashboard-controls",
        *open_control(3),
        "key right",
        "see Target: 22°",
        "see Not allowed",
        "wait 3200",
        "see Target: 21.5°",
    )


def test_graphs() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        "dashboard-rooms",
        "see Deckenlicht",
        *["key down"] * 9,
        "wait 300",
        "shot graph_card.ppm",
        "key enter",
        "see Last 24 hours",
        "wait 300",
        "shot graph_page.ppm",
        "key back",
    )
    requested = [r["statistic_ids"] for r in mock.statistics_requests]
    assert requested == [["sensor.temperature", "sensor.humidity"]] * 2


def test_trend_and_sensor_without_history() -> None:
    mock = MockHomeAssistant()
    del mock.states["sensor.cpu"]["a"]["state_class"]
    simulate(
        mock,
        "dashboard-system",
        "see 23.4 %",
        "wait 300",
        "shot trend.ppm",
        "key down",
        "key enter",
        "see No history available",
        "shot no_history.ppm",
    )
    assert [r["statistic_ids"] for r in mock.statistics_requests] == [
        ["sensor.download"],
        ["sensor.cpu"],
    ]


def test_graph_is_loaded_again_after_a_restart() -> None:
    mock = MockHomeAssistant()

    async def scenario(mock: MockHomeAssistant) -> None:
        await asyncio.sleep(1.5)
        await mock.stop()
        await asyncio.sleep(1)
        await mock.start()

    simulate(
        mock,
        "dashboard-system",
        "see 23.4 %",
        "wait 6000",
        "see 23.4 %",
        scenario=scenario,
    )
    assert len(mock.statistics_requests) == 2


def test_german_from_the_system() -> None:
    mock = MockHomeAssistant()
    mock.system_language = "de"
    output = simulate(
        mock,
        "dashboard-rooms",
        "see 20,6° / 21,5°",
        "see Geschlossen (HA)",
        "see Verriegelt",
        "see Nicht gefunden",
        "shot german_rooms.ppm",
        "key menu",
        "see Übersicht",
        "see Einstellungen",
        "shot german_menu.ppm",
    )
    assert "language de" in output


def test_german_controls() -> None:
    mock = MockHomeAssistant()
    mock.user_language = "de"
    simulate(
        mock,
        "dashboard-controls",
        "see 23° / 19-25°",
        *open_control(4)[1:-1],
        "see Zurück",
        "see Modus: Heizen/Kühlen",
        "see Voreinstellung: Keine",
        "shot german_climate.ppm",
        "key back",
        "key down",
        "key down",
        "key hold",
        "see Wert: 12,5 W",
        "key enter",
        "see Zahl eingeben",
        "type 7,5\r",
        "see Wert: 7,5 W",
        "wait 1000",
    )
    assert call_data(mock) == [("input_number.set_value", {"value": 7.5})]


def test_user_language_counts_before_the_system() -> None:
    mock = MockHomeAssistant()
    mock.system_language = "de"
    mock.user_language = "en"
    simulate(
        mock, "dashboard-rooms", "see 20.6° / 21.5°", "wait 500", "see 20.6° / 21.5°"
    )


def test_language_is_chosen_on_the_device() -> None:
    output = simulate(
        MockHomeAssistant(),
        "dashboard-rooms",
        "see 20.6° / 21.5°",
        "key menu",
        *["key down"] * 12,
        "key enter",
        "see Language: Automatic",
        *["key down"] * 3,
        "key enter",
        "see Deutsch",
        "key down",
        "key down",
        "key enter",
        "see Sprache: de",
        "shot german_settings.ppm",
        "key back",
        "see 20,6° / 21,5°",
    )
    assert "saved" in output


def test_language_during_the_setup() -> None:
    simulate(
        MockHomeAssistant(),
        None,
        "see With a phone",
        *["key down"] * 3,
        "key enter",
        "see Automatic",
        "key down",
        "key down",
        "key enter",
        "see Mit Handy oder PC",
        "shot german_setup.ppm",
        "key down",
        "key enter",
        "see Wähle dein Netz",
        setup=True,
    )


def test_language_file_on_the_card(tmp_path: Path) -> None:
    (tmp_path / "languages").mkdir()
    texts = {
        "_decimal": ",",
        "Settings": "Réglages",
        "Not found": "%s%n",  # Dangerous, must be ignored.
        "Overview": "",
    }
    (tmp_path / "languages/fr.json").write_text(json.dumps(texts))
    mock = MockHomeAssistant()
    mock.user_language = "fr"
    simulate(
        mock,
        "dashboard-rooms",
        "see 20,6° / 21,5°",
        "see Verrouillé",
        "see Not found",
        "key menu",
        "see Réglages",
        "see Overview",
        folder=tmp_path,
    )


def write_layout(folder: Path, **layout: object) -> Path:
    """Write layout.json."""
    (folder / "layout.json").write_text(json.dumps(layout))
    return folder


def test_layout_file(tmp_path: Path) -> None:
    folder = write_layout(
        tmp_path,
        columns=3,
        tile_height=60,
        colors={"background": "#002B36", "surface": "#073642"},
        menu=["dashboard-week", "lovelace"],
        dashboards={
            "dashboard-rooms": {"hide": ["lock.front_door", "history-graph"]},
            "dashboard-system": {"columns": 1},
        },
    )
    simulate(
        MockHomeAssistant(),
        "dashboard-rooms",
        # Longer names are shortened in three columns.
        "see Bettlicht",
        "gone Haustür",
        "gone Luftfeuchte",
        "shot layout_3.ppm",
        "key menu",
        "see Wochenplan",
        "gone Systeme",
        folder=folder,
    )
    simulate(
        MockHomeAssistant(),
        "dashboard-system",
        "see CPU",
        "shot layout_1.ppm",
        folder=folder,
    )


@pytest.mark.parametrize(
    ("layout", "error"),
    [
        ({"columns": 9}, "columns: must be a whole number from 1 to 3"),
        ({"colors": {"text": "red"}}, "colors.text: must look like #1D242E"),
        ({"dashboards": {"x": {"hide": [1]}}}, "x.hide: must be a list of texts"),
        ({"rows": 1}, "rows: unknown field"),
    ],
)
def test_layout_errors(tmp_path: Path, layout: dict, error: str) -> None:
    folder = write_layout(tmp_path, **layout)
    output = simulate(
        MockHomeAssistant(), "dashboard-rooms", "see Deckenlicht", folder=folder
    )
    assert f"layout: {error}" in output


def test_example_layout_is_valid(tmp_path: Path) -> None:
    example = (ROOT / "docs/layout.example.json").read_text()
    (tmp_path / "layout.json").write_text(example)
    output = simulate(
        MockHomeAssistant(), "dashboard-rooms", "see Deckenlicht", folder=tmp_path
    )
    assert "layout:" not in output


def test_german_is_complete() -> None:
    result = subprocess.run(
        [sys.executable, ROOT / "tools/check_languages.py"],
        capture_output=True,
        text=True,
        check=False,
    )
    assert result.returncode == 0, result.stdout
