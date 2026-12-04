#!/usr/bin/env python3
"""Build the README demo GIF from real Aphelion CLI output.

The script executes the checked-in programs, captures their actual stdout and
stderr, and renders those bytes in a terminal-style animation.  It does not
invent program output.  Commands are drawn as typed input; output lines are the
captured bytes from the invoked process.

Requires Pillow.  Usage:
    python tools/make_demo_gif.py [--aphelion PATH] [--output PATH]
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_OUTPUT = ROOT / "assets" / "aphelion-demo.gif"
WIDTH = 920
HEIGHT = 640
HEADER = 54
PAD = 16
LINE_HEIGHT = 22
FONT_SIZE = 16
TYPE_STEP = 2
TYPE_DELAY = 34
OUTPUT_DELAY = 80
HOLD_DELAY = 1300

COLORS = {
    "background": (14, 17, 23),
    "header": (22, 27, 34),
    "border": (48, 54, 61),
    "text": (201, 209, 217),
    "muted": (139, 148, 158),
    "prompt": (126, 231, 135),
    "command": (121, 192, 255),
    "accent": (255, 166, 87),
}


def font() -> ImageFont.FreeTypeFont:
    candidates = [
        Path("C:/Windows/Fonts/consola.ttf"),
        Path("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"),
        Path("/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"),
    ]
    for candidate in candidates:
        if candidate.is_file():
            return ImageFont.truetype(str(candidate), FONT_SIZE)
    return ImageFont.load_default()


def wrapped_lines(text: str, limit: int) -> list[str]:
    lines: list[str] = []
    for raw in text.splitlines():
        if raw == "":
            lines.append("")
            continue
        while len(raw) > limit:
            cut = raw.rfind(" ", 0, limit + 1)
            if cut <= 0:
                cut = limit
            lines.append(raw[:cut])
            raw = raw[cut:].lstrip()
        lines.append(raw)
    return lines


def render(lines: list[str], title: str) -> Image.Image:
    image = Image.new("RGB", (WIDTH, HEIGHT), COLORS["background"])
    draw = ImageDraw.Draw(image)
    active = font()
    max_lines = (HEIGHT - HEADER - PAD * 2) // LINE_HEIGHT
    visible = lines[-max_lines:]
    if len(lines) > max_lines:
        visible = ["… output scrolled …", *visible[-(max_lines - 1):]]

    draw.rectangle((0, 0, WIDTH, HEADER), fill=COLORS["header"])
    draw.line((0, HEADER, WIDTH, HEADER), fill=COLORS["border"], width=1)
    for index, color in enumerate(((255, 95, 86), (255, 189, 46), (39, 201, 63))):
        x = PAD + index * 22
        draw.ellipse((x, 20, x + 12, 32), fill=color)
    draw.text((PAD + 82, 17), title, font=active, fill=COLORS["muted"])

    y = HEADER + PAD
    for line in visible:
        if line.startswith("$ "):
            draw.text((PAD, y), "$", font=active, fill=COLORS["prompt"])
            draw.text((PAD + 20, y), line[2:], font=active, fill=COLORS["command"])
        elif line.startswith("> "):
            draw.text((PAD, y), ">", font=active, fill=COLORS["prompt"])
            draw.text((PAD + 20, y), line[2:], font=active, fill=COLORS["command"])
        else:
            draw.text((PAD, y), line, font=active, fill=COLORS["text"])
        y += LINE_HEIGHT
    draw.rectangle((0, 0, WIDTH - 1, HEIGHT - 1), outline=COLORS["border"])
    return image


def run(command: list[str], cwd: Path, stdin: str | None = None) -> str:
    result = subprocess.run(
        command,
        cwd=cwd,
        input=stdin,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=120,
    )
    if result.returncode != 0:
        raise SystemExit(
            f"command failed ({result.returncode}): {' '.join(command)}\n{result.stderr}"
        )
    return result.stdout


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--aphelion", type=Path, default=None)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()

    aphelion = args.aphelion or (ROOT / ("aphelion.exe" if sys.platform == "win32" else "aphelion"))
    if not aphelion.is_file():
        parser.error(f"Aphelion executable not found: {aphelion}")

    run_output = run([str(aphelion), "run", "examples/records.agne"], ROOT)
    repl_output = run(
        [str(aphelion), "repl"],
        ROOT,
        stdin='reveal(6 * 7)\nreveal("aphelion")\n:q\n',
    )

    source = ROOT / "examples" / "records.agne"
    with tempfile.TemporaryDirectory(prefix="aphelion-gif-") as temporary:
        work = Path(temporary)
        shutil.copyfile(source, work / "records.agne")
        compile_output = run([str(aphelion), "compile", "records.agne"], work)
        disasm_output = run([str(aphelion), "disasm", "records.apb"], work)

    # Keep the animation honest but compact: the disassembly is real, and the
    # scroll marker tells the viewer that it is a viewport over the full text.
    # Show the instruction section (the interesting part) rather than the
    # constant/global tables.
    disasm_lines = disasm_output.splitlines()
    if len(disasm_lines) > 27:
        disasm_output = (
            disasm_lines[0]
            + "\n… (tables omitted; full output in the terminal)\n"
            + "\n".join(disasm_lines[-25:])
        )

    version = run([str(aphelion), "--version"], ROOT).strip()
    repl_commands = ["reveal(6 * 7)", "reveal(\"aphelion\")"]
    repl_lines = repl_output.splitlines()
    repl_segment = [f"$ aphelion repl"]
    for index, command in enumerate(repl_commands):
        repl_segment.append(f"> {command}")
        if index < len(repl_lines):
            repl_segment.append(repl_lines[index])

    segments: list[list[str]] = [
        [f"$ aphelion --version", version],
        [f"$ aphelion run examples/records.agne", *run_output.splitlines()],
        [f"$ aphelion compile records.agne",
         *compile_output.splitlines(),
         f"$ aphelion disasm records.apb",
         *disasm_output.splitlines()],
        repl_segment,
    ]

    frames: list[Image.Image] = []
    durations: list[int] = []
    shown: list[str] = []

    def append_typed(prefix: str, text: str) -> None:
        for end in range(TYPE_STEP, len(text) + TYPE_STEP, TYPE_STEP):
            typed = prefix + text[:end]
            frames.append(render([*shown, typed],
                                 "Aphelion 0.2.0 — captured CLI output"))
            durations.append(TYPE_DELAY)

    for segment in segments:
        for line in segment:
            if line.startswith(">"):
                append_typed("> ", line[1:].strip())
                shown.append("> " + line[1:].strip())
                continue
            if line.startswith("$ "):
                append_typed("$ ", line[2:])
                shown.append(line)
                continue
            for wrapped in wrapped_lines(line, 100):
                shown.append(wrapped)
                frames.append(render(shown,
                                     "Aphelion 0.2.0 — captured CLI output"))
                durations.append(OUTPUT_DELAY)
        frames.append(render(shown, "Aphelion 0.2.0 — captured CLI output"))
        durations.append(HOLD_DELAY)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    frames[0].save(
        args.output,
        save_all=True,
        append_images=frames[1:],
        duration=durations,
        loop=0,
        optimize=True,
        disposal=2,
    )
    print(f"wrote {args.output} ({args.output.stat().st_size} bytes, {len(frames)} frames)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
