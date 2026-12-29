"""End-to-end tests of the maintenance area. All actions go to the mock only."""

from pathlib import Path

import pytest
from test_simulator import services, simulate

from mock_ha import MockHomeAssistant

ROOMS = "dashboard-rooms"
PIN = "2468"
# The menu starts at the shown view; the maintenance row is the last but one.
MENU = ["see 70 %", "key menu", "see Maintenance", *["key down"] * 12, "key up"]
OPEN = [
    *MENU,
    "key enter",
    "see Enter the PIN",
    f"type {PIN}\n",
    "see Shut down the host",
]
# Rows of the area: updates, repairs, errors, then the actions.
CHECK, RELOAD, BACKUP, APPS, RESTART, REBOOT, SHUTDOWN, CHANGE_PIN = range(4, 12)


def choose(row: int) -> list[str]:
    """Focus a row of the area, counted from 1, and press it."""
    return [*["key down"] * row, "key enter"]


CONFIRM = ["see Confirm", "key down", "key enter"]


def test_area_is_off_by_default() -> None:
    mock = MockHomeAssistant()
    simulate(mock, ROOMS, "see 70 %", "key menu", "see Settings", "gone Maintenance")


def test_overview() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        "see Enter the PIN",
        "type 24",
        "shot pin.ppm",
        "type 68\n",
        "see Home Assistant 2026.12.3, connected",
        "see Updates: 1",
        "see Repairs: 1",
        "see Last errors: 1",
        "see Shut down the host",
        "shot maintenance.ppm",
        *choose(2),
        "see Deprecated yaml",
        "see mqtt",
        "key back",
        "key down",
        "key enter",
        "see Unable to connect to the broker",
        "shot errors.ppm",
        "key back",
        *["key down"] * 5,
        "shot maintenance_actions.ppm",
        pin=PIN,
    )
    assert not mock.calls


def test_overview_in_german() -> None:
    mock = MockHomeAssistant()
    mock.user_language = "de"
    commands = [
        "see 70 %",
        "wait 300",
        "key menu",
        "see Wartung",
        *["key down"] * 12,
        "key up",
        "key enter",
        f"type {PIN}\n",
        "see Host herunterfahren",
        "shot maintenance_de.ppm",
        *choose(SHUTDOWN),
        "see NICHT wieder einschalten",
        "shot shutdown_de.ppm",
    ]
    simulate(mock, ROOMS, *commands, pin=PIN)
    assert not mock.calls


def test_pin_by_touch() -> None:
    mock = MockHomeAssistant()
    # 2, 4, 6, 8, then the check mark.
    keys = ((160, 91), (56, 129), (264, 129), (160, 167), (264, 205))
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        "see Enter the PIN",
        *(f"touch {x} {y}" for x, y in keys),
        "see Updates: 1",
        pin=PIN,
    )


def test_wrong_pin_costs_time() -> None:
    mock = MockHomeAssistant()
    output = simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        "see Enter the PIN",
        "type 1111\n",
        "see Wrong PIN",
        "type 1111\n",
        "type 1111\n",
        "see Wait",
        "shot pin_wait.ppm",
        f"type {PIN}\n",
        "wait 200",
        "gone Updates",
        "gone Wait",
        f"type {PIN}\n",
        "see Updates: 1",
        pin=PIN,
    )
    counts = [line for line in output.splitlines() if line.startswith("pin failures")]
    assert counts == [f"pin failures {count}" for count in (1, 2, 3, 0)]


def test_restart_of_the_device_does_not_skip_the_delay() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        "see Wait",
        f"type {PIN}\n",
        "wait 100",
        "gone Updates",
        pin=PIN,
        pin_failures=6,
    )


def test_first_pin_is_chosen_on_the_device() -> None:
    mock = MockHomeAssistant()
    output = simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        "see New PIN",
        "type 12\n",
        "see needs 4 to 8 digits",
        "type 1234\n",
        "see Repeat",
        "type 4321\n",
        "see The PINs are different",
        "type 1234\n",
        "see Repeat",
        "type 1234\n",
        "see Updates: 1",
        pin="",
    )
    assert "maintenance=1 pin=1234" in output


def test_pin_is_changed() -> None:
    mock = MockHomeAssistant()
    output = simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(CHANGE_PIN),
        "see New PIN",
        "type 9999\n",
        "see Repeat",
        "type 9999\n",
        "see The PIN was changed",
        pin=PIN,
    )
    assert "pin=9999" in output


def test_file_does_not_replace_the_pin(tmp_path: Path) -> None:
    mock = MockHomeAssistant()
    card = tmp_path / "config.json"
    card.write_text(
        '{"wifi": {"ssid": "Zuhause"}, "home_assistant": {"url": "{url}", '
        '"token": "mock-token"}, "device": {"pin": "0000"}}'
    )
    output = simulate(
        mock,
        ROOMS,
        "see 70 %",
        "offer",
        "see Import it?",
        "key down",
        "key enter",
        "see The PIN can only be changed in the maintenance area",
        "see Choose the dashboard",
        "key enter",
        "wait 100",
        card=card,
        pin=PIN,
    )
    # The simulator reads the file into its own saved settings, which have the PIN.
    assert f"pin={PIN}" in output
    assert "pin=0000" not in output


def test_check_needs_no_question() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock, ROOMS, *OPEN, *choose(CHECK), "see The configuration is valid", pin=PIN
    )
    assert services(mock) == ["homeassistant.check_config"]


@pytest.mark.parametrize(
    ("row", "question", "service", "result"),
    [
        (RELOAD, "Reload the YAML", "homeassistant.reload_all", "Done"),
        (
            BACKUP,
            "Create a backup now?",
            "backup.create_automatic",
            "backup was created",
        ),
    ],
)
def test_simple_actions(row: int, question: str, service: str, result: str) -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(row),
        f"see {question}",
        *CONFIRM,
        f"see {result}",
        pin=PIN,
    )
    assert services(mock) == [service]


def test_cancel_does_nothing() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(SHUTDOWN),
        "see CANNOT turn the virtual machine",
        "shot shutdown.ppm",
        "key enter",
        "gone CANNOT",
        "wait 200",
        pin=PIN,
    )
    assert not mock.calls


@pytest.mark.parametrize(
    ("row", "service"),
    [(RESTART, "homeassistant.restart"), (REBOOT, "hassio.host_reboot")],
)
def test_restart_with_progress(row: int, service: str) -> None:
    mock = MockHomeAssistant()
    mock.offline_seconds = mock.starting_seconds = 2
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(row),
        *CONFIRM,
        "see Waiting until Home Assistant is back",
        "shot restart_offline.ppm",
        "see is starting...",
        "see Home Assistant is running again",
        "shot restart_done.ppm",
        "key enter",
        "see Home Assistant 2026.12.3, connected",
        "see Updates: 1",
        pin=PIN,
    )
    assert services(mock) == ["homeassistant.check_config", service]


def test_no_restart_with_a_broken_configuration() -> None:
    mock = MockHomeAssistant()
    mock.config_error = "Integration error: demo"
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(RESTART),
        *CONFIRM,
        "see Integration error: demo",
        "shot restart_refused.ppm",
        pin=PIN,
    )
    assert services(mock) == ["homeassistant.check_config"]


def test_shutdown() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(SHUTDOWN),
        *CONFIRM,
        "see Home Assistant is off",
        "shot shutdown_done.ppm",
        pin=PIN,
    )
    assert services(mock) == ["hassio.host_shutdown"]


def test_update_with_progress() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(1),
        "see Home Assistant Core  2026.12.4",
        "shot updates.ppm",
        "key down",
        "key enter",
        "see Install Home Assistant Core 2026.12.4?",
        "see A backup is made first",
        "shot update_question.ppm",
        *CONFIRM,
        "see Done",
        pin=PIN,
    )
    (call,) = mock.calls
    assert call["target"] == {"entity_id": "update.core"}
    assert call["service_data"] == {"backup": True}


def test_app_restart() -> None:
    mock = MockHomeAssistant()
    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(APPS),
        "see Terminal & SSH",
        "shot apps.ppm",
        "key down",
        "key enter",
        "see Restart the app Mosquitto broker?",
        *CONFIRM,
        "see Done",
        pin=PIN,
    )
    (call,) = mock.calls
    assert (call["service"], call["service_data"]) == (
        "app_restart",
        {"app": "core_mosquitto"},
    )


def test_normal_user_sees_no_actions() -> None:
    mock = MockHomeAssistant()
    mock.admin = False
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        f"type {PIN}\n",
        "see Only for administrators",
        "see Updates: 1",
        "gone Restart Home Assistant",
        "shot normal_user.ppm",
        pin=PIN,
    )


def test_missing_actions_are_hidden() -> None:
    mock = MockHomeAssistant()
    del mock.maintenance["services"]["hassio"]
    del mock.maintenance["services"]["backup"]
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        f"type {PIN}\n",
        "see Restart Home Assistant",
        "gone Restart an app",
        "gone Shut down the host",
        "gone Create a backup",
        pin=PIN,
    )


def test_list_of_actions_is_too_large() -> None:
    mock = MockHomeAssistant()
    mock.oversized = {"get_services"}
    simulate(
        mock,
        ROOMS,
        *MENU,
        "key enter",
        f"type {PIN}\n",
        "see The actions could not be loaded",
        "see Repairs: 1",
        pin=PIN,
    )


def test_area_locks_itself() -> None:
    mock = MockHomeAssistant()
    # 4 s in the simulator.
    simulate(mock, ROOMS, *OPEN, "wait 4500", "gone Updates", "see 70 %", pin=PIN)


def test_job_continues_in_the_background() -> None:
    mock = MockHomeAssistant()
    mock.offline_seconds = 2

    simulate(
        mock,
        ROOMS,
        *OPEN,
        *choose(RESTART),
        *CONFIRM,
        "see Waiting until",
        "key enter",
        "see not connected",
        "see Restart Home Assistant",
        "key back",
        "gone not connected",
        "see 70 %",
        "wait 3500",
        "see 70 %",
        pin=PIN,
    )
    assert mock.logins == 2
