"""Compare a language file with the texts in the code, or write a template.

Run with: uv run --no-project tools/check_languages.py [FILE]
          uv run --no-project tools/check_languages.py --template > fr.json
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).parent.parent
COMPONENTS = ROOT / "firmware/components"
GERMAN = COMPONENTS / "ui/languages/de.json"
LITERAL = r'"(?:[^"\\\n]|\\.)*"'
SEQUENCE = rf"{LITERAL}(?:\s*{LITERAL})*"


def decode(sequence: str) -> str:
    """Join adjacent C string literals."""
    return "".join(
        json.loads(re.sub(r"\\(?![\"\\nrt])", r"\\\\", part))
        for part in re.findall(LITERAL, sequence)
    )


def texts() -> tuple[set[str], set[str]]:
    """Return the marked texts and all string literals of the firmware."""
    marked, every = set(), set()
    folders = (COMPONENTS, ROOT / "firmware/main")
    for path in sorted(p for f in folders for p in f.rglob("*.c")):
        if "fonts" in path.parts:
            continue
        code = path.read_text()
        every |= {decode(s) for s in re.findall(SEQUENCE, code)}
        marked |= {decode(s) for s in re.findall(rf"\b(?:tr|N_)\(({SEQUENCE})\)", code)}
    return marked, every


def conversions(text: str) -> list[str]:
    """Return the printf conversions of a text."""
    return re.findall(r"%[0-9.\-+ #lhz]*[a-zA-Z]", text)


def problems(path: Path) -> list[str]:
    """Return everything that is wrong with a language file."""
    language: dict[str, str] = json.loads(path.read_text())
    marked, every = texts()
    found = [f"missing: {text!r}" for text in sorted(marked - language.keys())]
    for key, text in language.items():
        if key == "_name":
            continue
        if key not in every:
            found.append(f"not in the code: {key!r}")
        if conversions(key) != conversions(text):
            found.append(f"other placeholders: {key!r}")
    return found


def main() -> None:
    """Run the check."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path, nargs="?", default=GERMAN)
    parser.add_argument("--template", action="store_true")
    arguments = parser.parse_args()
    if arguments.template:
        keys = json.loads(GERMAN.read_text())
        template = {key: "." if key == "_decimal" else "" for key in keys}
        print(json.dumps(template, indent=2, ensure_ascii=False))
        return
    found = problems(arguments.file)
    print("\n".join(found) or "ok")
    sys.exit(bool(found))


if __name__ == "__main__":
    main()
